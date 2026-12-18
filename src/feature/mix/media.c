/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "media.h"

#if defined(USE_FFMPEG) && !defined(DISABLE_THREADING)
#include "feature/ffmpeg/ffmpeg-common.h"
#if defined(FFMPEG_USE_PACKETS) && defined(FFMPEG_USE_CODECPAR) && defined(USE_LIBSWRESAMPLE)
#define MIX_MEDIA
#endif
#endif

#ifdef MIX_MEDIA
#include <mgba/core/log.h>
#include <mgba-util/math.h>
#include <mgba-util/threading.h>

#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>

mLOG_DECLARE_CATEGORY(MIX_MEDIA);
mLOG_DEFINE_CATEGORY(MIX_MEDIA, "Mix media", "feature.mix.media");

#define PICTURES 8
#define MAX_WIDTH 1920
#define MAX_HEIGHT 1080
// Sound and picture are read far apart in some files; this is too far
#define MAX_QUEUED_BYTES (128 << 20)

struct mPacketNode {
	AVPacket* packet;
	struct mPacketNode* next;
};

struct mPacketQueue {
	struct mPacketNode* first;
	struct mPacketNode* last;
	size_t bytes;
};

struct mMixMedia {
	struct mLogger* logger;
	char* path;
	struct mMixMediaOptions options;
	Thread thread;
	Mutex mutex;
	// For everything: there are at most two threads
	Condition cond;

	// Guarded by the mutex
	bool quit;
	bool ready;
	bool failed;
	bool audioDone;
	bool videoDone;
	int16_t* ring;
	size_t ringSize;
	size_t ringRead;
	size_t ringFill;
	struct mMixPicture pictures[PICTURES];
	int pictureRead;
	int pictureFill; // with the one that the caller has
	bool pictureHeld;
	double pictureEnd;

	// Constant once ready
	unsigned rate;
	double duration;

	// The decoder thread's own
	AVFormatContext* format;
	AVCodecContext* audio;
	AVCodecContext* video;
	int audioStream;
	int videoStream;
	struct mPacketQueue audioQueue;
	struct mPacketQueue videoQueue;
	bool fileEnd;
	bool audioEnd;
	bool videoEnd;
	AVFrame* frame;
	SwrContext* resampler;
	int resamplerFormat;
	int resamplerChannels;
	int resamplerRate;
	struct SwsContext* scaler;
	int16_t* converted;
	int convertedSize;
	int64_t position;  // of the next sample from the decoder, in stereo pairs
	int64_t skipTo;
	int64_t loopStart;
	int64_t loopEnd;   // 0 for the end of the file
	double videoBase;  // added to the file's times after a loop
	double videoLast;
	bool audioStarted;
	int errors;
};

bool mMixMediaSupported(void) {
	return true;
}

static void _queuePush(struct mPacketQueue* queue, AVPacket* packet) {
	struct mPacketNode* node = malloc(sizeof(*node));
	node->packet = packet;
	node->next = NULL;
	if (queue->last) {
		queue->last->next = node;
	} else {
		queue->first = node;
	}
	queue->last = node;
	queue->bytes += packet->size;
}

static AVPacket* _queuePop(struct mPacketQueue* queue) {
	struct mPacketNode* node = queue->first;
	if (!node) {
		return NULL;
	}
	AVPacket* packet = node->packet;
	queue->first = node->next;
	if (!queue->first) {
		queue->last = NULL;
	}
	queue->bytes -= packet->size;
	free(node);
	return packet;
}

static void _queueClear(struct mPacketQueue* queue) {
	AVPacket* packet;
	while ((packet = _queuePop(queue))) {
		av_packet_free(&packet);
	}
}

static void _closeFile(struct mMixMedia* media) {
	_queueClear(&media->audioQueue);
	_queueClear(&media->videoQueue);
	avcodec_free_context(&media->audio);
	avcodec_free_context(&media->video);
	if (media->format) {
		avformat_close_input(&media->format);
	}
}

static AVCodecContext* _openStream(struct mMixMedia* media, int index) {
	const AVCodecParameters* params = media->format->streams[index]->codecpar;
	const AVCodec* codec = avcodec_find_decoder(params->codec_id);
	if (!codec) {
		return NULL;
	}
	AVCodecContext* context = avcodec_alloc_context3(codec);
	if (!context) {
		return NULL;
	}
	context->pkt_timebase = media->format->streams[index]->time_base;
	if (params->codec_type == AVMEDIA_TYPE_VIDEO) {
		context->thread_count = 4;
	}
	if (avcodec_parameters_to_context(context, params) < 0 || avcodec_open2(context, codec, NULL) < 0) {
		avcodec_free_context(&context);
	}
	return context;
}

static int _interrupted(void* context) {
	struct mMixMedia* media = context;
	MutexLock(&media->mutex);
	bool quit = media->quit;
	MutexUnlock(&media->mutex);
	return quit;
}

static bool _openFile(struct mMixMedia* media) {
	media->audioStream = -1;
	media->videoStream = -1;
	media->fileEnd = false;
	media->audioStarted = false;
	media->position = 0;
	media->format = avformat_alloc_context();
	if (!media->format) {
		return false;
	}
	media->format->interrupt_callback.callback = _interrupted;
	media->format->interrupt_callback.opaque = media;
	// On failure this frees the context
	if (avformat_open_input(&media->format, media->path, NULL, NULL) < 0) {
		return false;
	}
	if (avformat_find_stream_info(media->format, NULL) < 0) {
		return false;
	}
	int stream = av_find_best_stream(media->format, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
	if (stream >= 0) {
		media->audio = _openStream(media, stream);
		if (media->audio && media->audio->sample_rate > 0) {
			media->audioStream = stream;
		}
	}
	if (media->options.video) {
		stream = av_find_best_stream(media->format, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
		if (stream >= 0) {
			media->video = _openStream(media, stream);
			if (media->video) {
				media->videoStream = stream;
			}
		}
	}
	unsigned i;
	for (i = 0; i < media->format->nb_streams; ++i) {
		if ((int) i != media->audioStream && (int) i != media->videoStream) {
			media->format->streams[i]->discard = AVDISCARD_ALL;
		}
	}
	media->audioEnd = media->audioStream < 0;
	media->videoEnd = media->videoStream < 0;
	return media->audioStream >= 0 || media->videoStream >= 0;
}

static int64_t _tag(struct mMixMedia* media, const char* name) {
	const AVDictionaryEntry* entry = av_dict_get(media->format->streams[media->audioStream]->metadata, name, NULL, 0);
	if (!entry) {
		entry = av_dict_get(media->format->metadata, name, NULL, 0);
	}
	return entry ? strtoll(entry->value, NULL, 10) : -1;
}

static void _findLoop(struct mMixMedia* media) {
	if (!media->options.loop || media->audioStream < 0 || media->videoStream >= 0) {
		return;
	}
	int64_t start = _tag(media, "LOOPSTART");
	int64_t end = _tag(media, "LOOPEND");
	int64_t length = _tag(media, "LOOPLENGTH");
	if (start >= 0 && length > 0) {
		end = start + length;
	}
	if (media->options.loopStart >= 0) {
		start = llrint(media->options.loopStart * media->rate);
		end = 0;
	}
	if (media->options.loopEnd >= 0) {
		end = llrint(media->options.loopEnd * media->rate);
	}
	media->loopStart = start > 0 ? start : 0;
	media->loopEnd = end > media->loopStart ? end : 0;
}

static double _fileStart(const struct mMixMedia* media) {
	return media->format->start_time == AV_NOPTS_VALUE ? 0 : media->format->start_time / (double) AV_TIME_BASE;
}

/* Puts samples in the ring, waiting for room. Returns false to quit. */
static bool _pushSamples(struct mMixMedia* media, const int16_t* samples, size_t count) {
	MutexLock(&media->mutex);
	while (count && !media->quit) {
		size_t room = media->ringSize - media->ringFill;
		if (!room) {
			ConditionWait(&media->cond, &media->mutex);
			continue;
		}
		size_t write = (media->ringRead + media->ringFill) % media->ringSize;
		size_t n = room < count ? room : count;
		if (n > media->ringSize - write) {
			n = media->ringSize - write;
		}
		if (samples) {
			memcpy(&media->ring[write * 2], samples, n * 2 * sizeof(*samples));
			samples += n * 2;
		} else {
			memset(&media->ring[write * 2], 0, n * 2 * sizeof(*samples));
		}
		media->ringFill += n;
		count -= n;
		ConditionWake(&media->cond);
	}
	bool quit = media->quit;
	MutexUnlock(&media->mutex);
	return !quit;
}

static bool _configureResampler(struct mMixMedia* media) {
	const AVFrame* frame = media->frame;
#ifdef FFMPEG_USE_NEW_CH_LAYOUT
	int channels = frame->ch_layout.nb_channels;
#else
	int channels = frame->channels;
#endif
	if (media->resampler && frame->format == media->resamplerFormat && channels == media->resamplerChannels && frame->sample_rate == media->resamplerRate) {
		return true;
	}
	swr_free(&media->resampler);
#ifdef FFMPEG_USE_NEW_CH_LAYOUT
	AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
	AVChannelLayout input;
	if (frame->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) {
		av_channel_layout_default(&input, channels);
	} else {
		memset(&input, 0, sizeof(input));
		av_channel_layout_copy(&input, &frame->ch_layout);
	}
	swr_alloc_set_opts2(&media->resampler, &stereo, AV_SAMPLE_FMT_S16, media->rate, &input, frame->format, frame->sample_rate, 0, NULL);
	av_channel_layout_uninit(&input);
#else
	int64_t input = frame->channel_layout ? (int64_t) frame->channel_layout : av_get_default_channel_layout(channels);
	media->resampler = swr_alloc_set_opts(NULL, AV_CH_LAYOUT_STEREO, AV_SAMPLE_FMT_S16, media->rate, input, frame->format, frame->sample_rate, 0, NULL);
#endif
	if (!media->resampler || swr_init(media->resampler) < 0) {
		swr_free(&media->resampler);
		return false;
	}
	media->resamplerFormat = frame->format;
	media->resamplerChannels = channels;
	media->resamplerRate = frame->sample_rate;
	return true;
}

static bool _convertSamples(struct mMixMedia* media, int* count) {
	if (!_configureResampler(media)) {
		return false;
	}
	int room = swr_get_out_samples(media->resampler, media->frame->nb_samples);
	if (room > media->convertedSize) {
		int16_t* converted = realloc(media->converted, room * 2 * sizeof(*converted));
		if (!converted) {
			return false;
		}
		media->converted = converted;
		media->convertedSize = room;
	}
	uint8_t* out = (uint8_t*) media->converted;
	*count = swr_convert(media->resampler, &out, media->convertedSize, (const uint8_t**) media->frame->extended_data, media->frame->nb_samples);
	return *count >= 0;
}

/* Sends a stream's next packet to its decoder, or reads from the file until there is one */
static void _feed(struct mMixMedia* media, AVCodecContext* codec, struct mPacketQueue* queue) {
	while (!queue->first && !media->fileEnd) {
		AVPacket* packet = av_packet_alloc();
		if (!packet || av_read_frame(media->format, packet) < 0 || media->audioQueue.bytes + media->videoQueue.bytes > MAX_QUEUED_BYTES) {
			av_packet_free(&packet);
			media->fileEnd = true;
			break;
		}
		if (packet->stream_index == media->audioStream) {
			_queuePush(&media->audioQueue, packet);
		} else if (packet->stream_index == media->videoStream) {
			_queuePush(&media->videoQueue, packet);
		} else {
			av_packet_free(&packet);
		}
	}
	// With nothing left this is NULL, which makes the decoder give its last frames
	AVPacket* packet = _queuePop(queue);
	avcodec_send_packet(codec, packet);
	av_packet_free(&packet);
}

// Damaged parts are skipped, up to a point
static bool _isEnd(struct mMixMedia* media, int result) {
	return result == AVERROR_EOF || ++media->errors > 500;
}

static bool _decodeAudio(struct mMixMedia* media) {
	int result = avcodec_receive_frame(media->audio, media->frame);
	if (result == AVERROR(EAGAIN)) {
		_feed(media, media->audio, &media->audioQueue);
		return true;
	}
	if (result < 0) {
		media->audioEnd = _isEnd(media, result);
		return true;
	}
	media->errors = 0;
	if (!media->audioStarted) {
		media->audioStarted = true;
		if (media->videoStream >= 0 && media->frame->best_effort_timestamp != AV_NOPTS_VALUE) {
			double start = media->frame->best_effort_timestamp * av_q2d(media->format->streams[media->audioStream]->time_base) - _fileStart(media);
			if (start > 0.01 && start < 60 && !_pushSamples(media, NULL, start * media->rate)) {
				return false;
			}
		}
	}
	int count = 0;
	bool ok = _convertSamples(media, &count);
	av_frame_unref(media->frame);
	if (!ok) {
		return true;
	}
	int64_t from = media->position;
	int64_t to = from + count;
	media->position = to;
	const int16_t* samples = media->converted;
	if (media->loopEnd && to >= media->loopEnd) {
		to = media->loopEnd;
		media->audioEnd = true;
	}
	if (from < media->skipTo) {
		if (to <= media->skipTo) {
			return true;
		}
		samples += (media->skipTo - from) * 2;
		from = media->skipTo;
	}
	return to <= from || _pushSamples(media, samples, to - from);
}

static void _decodeVideo(struct mMixMedia* media) {
	int result = avcodec_receive_frame(media->video, media->frame);
	if (result == AVERROR(EAGAIN)) {
		_feed(media, media->video, &media->videoQueue);
		return;
	}
	if (result < 0) {
		media->videoEnd = _isEnd(media, result);
		return;
	}
	media->errors = 0;
	AVFrame* frame = media->frame;
	const AVStream* stream = media->format->streams[media->videoStream];
	double step = stream->avg_frame_rate.num > 0 && stream->avg_frame_rate.den > 0 ? 1 / av_q2d(stream->avg_frame_rate) : 1 / 30.;
	double time = media->videoLast + step;
	if (frame->best_effort_timestamp != AV_NOPTS_VALUE) {
		time = frame->best_effort_timestamp * av_q2d(stream->time_base) - _fileStart(media) + media->videoBase;
	}

	// The size with square pixels
	int width = frame->width;
	int height = frame->height;
	AVRational ratio = av_guess_sample_aspect_ratio(media->format, media->format->streams[media->videoStream], frame);
	if (ratio.num > 0 && ratio.den > 0) {
		width = av_rescale(width, ratio.num, ratio.den);
	}
	if (width > MAX_WIDTH) {
		height = av_rescale(height, MAX_WIDTH, width);
		width = MAX_WIDTH;
	}
	if (height > MAX_HEIGHT) {
		width = av_rescale(width, MAX_HEIGHT, height);
		height = MAX_HEIGHT;
	}
	if (width < 1 || height < 1) {
		av_frame_unref(frame);
		return;
	}

	media->scaler = sws_getCachedContext(media->scaler, frame->width, frame->height, frame->format, width, height, AV_PIX_FMT_RGBA, SWS_BILINEAR, NULL, NULL, NULL);
	// Only this thread adds pictures, and the caller checked that there is room for one
	MutexLock(&media->mutex);
	struct mMixPicture* picture = &media->pictures[(media->pictureRead + media->pictureFill) % PICTURES];
	MutexUnlock(&media->mutex);
	if (picture->width != width || picture->height != height) {
		av_freep(&picture->pixels);
		picture->pixels = av_malloc(av_image_get_buffer_size(AV_PIX_FMT_RGBA, width, height, 1) + 64);
		picture->width = width;
		picture->height = height;
	}
	if (!media->scaler || !picture->pixels) {
		picture->width = 0;
		av_frame_unref(frame);
		return;
	}
	bool hd = frame->colorspace == AVCOL_SPC_BT709 || (frame->colorspace == AVCOL_SPC_UNSPECIFIED && frame->height >= 720);
	const int* matrix = sws_getCoefficients(hd ? SWS_CS_ITU709 : SWS_CS_ITU601);
	sws_setColorspaceDetails(media->scaler, matrix, frame->color_range == AVCOL_RANGE_JPEG, matrix, 1, 0, 1 << 16, 1 << 16);
	uint8_t* planes[4] = { picture->pixels };
	int strides[4] = { width * 4 };
	sws_scale(media->scaler, (const uint8_t* const*) frame->data, frame->linesize, 0, frame->height, planes, strides);
	av_frame_unref(frame);
	picture->time = time;
	media->videoLast = time;

	MutexLock(&media->mutex);
	++media->pictureFill;
	media->pictureEnd = time + step;
	ConditionWake(&media->cond);
	MutexUnlock(&media->mutex);
}

/* Starts over after a loop's end. Going through the file again from its start, rather than
 * seeking, makes the loop exact to the sample in every format. */
static bool _restart(struct mMixMedia* media) {
	if (!media->options.loop) {
		return false;
	}
	if (media->videoStream >= 0) {
		double length = media->videoLast - media->videoBase;
		if (length <= 0) {
			return false;
		}
		media->videoBase = media->pictureEnd;
	} else if (media->position <= media->loopStart) {
		return false;
	}
	_closeFile(media);
	media->skipTo = media->loopStart;
	return _openFile(media);
}

static THREAD_ENTRY _mediaThread(void* context) {
	struct mMixMedia* media = context;
	ThreadSetName("Mix media");
	mLogSetThreadLogger(media->logger);

	bool ok = _openFile(media);
	if (ok && media->options.video && media->videoStream < 0) {
		ok = false;
	}
	if (ok) {
		if (media->audioStream >= 0) {
			media->rate = media->audio->sample_rate;
			media->ringSize = media->rate * 3 / 2;
			media->ring = malloc(media->ringSize * 2 * sizeof(*media->ring));
			ok = media->ring;
			_findLoop(media);
		}
		if (media->format->duration != AV_NOPTS_VALUE) {
			media->duration = media->format->duration / (double) AV_TIME_BASE;
		}
		media->frame = av_frame_alloc();
	}
	if (!ok) {
		if (!_interrupted(media)) {
			mLOG(MIX_MEDIA, WARN, "Can't play %s", media->path);
		}
		MutexLock(&media->mutex);
		media->failed = true;
		media->ready = true;
		media->audioDone = true;
		media->videoDone = true;
		ConditionWake(&media->cond);
		MutexUnlock(&media->mutex);
		_closeFile(media);
		THREAD_EXIT(0);
	}

	MutexLock(&media->mutex);
	media->audioDone = media->audioEnd;
	media->videoDone = media->videoEnd;
	while (!media->quit) {
		bool wantAudio = !media->audioEnd && media->ringFill < media->ringSize / 4 * 3;
		bool wantVideo = !media->videoEnd && media->pictureFill < PICTURES;
		if (!media->ready && media->ringFill * 8 >= media->ringSize) {
			media->ready = true;
			ConditionWake(&media->cond);
		}
		if (!media->ready && media->pictureFill && media->audioStream < 0) {
			media->ready = true;
			ConditionWake(&media->cond);
		}
		if (media->audioEnd && media->videoEnd) {
			MutexUnlock(&media->mutex);
			bool restarted = _restart(media);
			MutexLock(&media->mutex);
			if (restarted) {
				continue;
			}
			media->audioEnd = true;
			media->videoEnd = true;
			media->audioDone = true;
			media->videoDone = true;
			media->ready = true;
			ConditionWake(&media->cond);
			break;
		}
		if (media->audioEnd && !media->options.loop) {
			media->audioDone = true;
			media->ready = true;
			ConditionWake(&media->cond);
		}
		if (!wantAudio && !wantVideo) {
			ConditionWait(&media->cond, &media->mutex);
			continue;
		}
		// The sound first, unless there is plenty
		bool audio = wantAudio && (!wantVideo || media->ringFill * 4 < media->ringSize);
		MutexUnlock(&media->mutex);
		if (audio) {
			_decodeAudio(media);
		} else {
			_decodeVideo(media);
		}
		MutexLock(&media->mutex);
	}
	MutexUnlock(&media->mutex);

	_closeFile(media);
	THREAD_EXIT(0);
}

struct mMixMedia* mMixMediaOpen(const char* path, const struct mMixMediaOptions* options) {
	struct mMixMedia* media = calloc(1, sizeof(*media));
	if (!media) {
		return NULL;
	}
	media->path = strdup(path);
	media->options = *options;
	media->logger = mLogGetContext();
	media->audioStream = -1;
	media->videoStream = -1;
	MutexInit(&media->mutex);
	ConditionInit(&media->cond);
	if (ThreadCreate(&media->thread, _mediaThread, media)) {
		ConditionDeinit(&media->cond);
		MutexDeinit(&media->mutex);
		free(media->path);
		free(media);
		return NULL;
	}
	return media;
}

void mMixMediaClose(struct mMixMedia* media) {
	if (!media) {
		return;
	}
	MutexLock(&media->mutex);
	media->quit = true;
	ConditionWake(&media->cond);
	MutexUnlock(&media->mutex);
	ThreadJoin(&media->thread);
	ConditionDeinit(&media->cond);
	MutexDeinit(&media->mutex);

	int i;
	for (i = 0; i < PICTURES; ++i) {
		av_freep(&media->pictures[i].pixels);
	}
	av_frame_free(&media->frame);
	swr_free(&media->resampler);
	sws_freeContext(media->scaler);
	free(media->converted);
	free(media->ring);
	free(media->path);
	free(media);
}

bool mMixMediaReady(struct mMixMedia* media) {
	MutexLock(&media->mutex);
	bool ready = media->ready;
	MutexUnlock(&media->mutex);
	return ready;
}

void mMixMediaWait(struct mMixMedia* media) {
	MutexLock(&media->mutex);
	while (!media->ready) {
		ConditionWait(&media->cond, &media->mutex);
	}
	MutexUnlock(&media->mutex);
}

bool mMixMediaFailed(struct mMixMedia* media) {
	MutexLock(&media->mutex);
	bool failed = media->failed;
	MutexUnlock(&media->mutex);
	return failed;
}

unsigned mMixMediaRate(const struct mMixMedia* media) {
	return media->rate;
}

double mMixMediaDuration(const struct mMixMedia* media) {
	return media->duration;
}

size_t mMixMediaRead(struct mMixMedia* media, int16_t* samples, size_t count) {
	size_t done = 0;
	int tries = 0;
	MutexLock(&media->mutex);
	while (done < count) {
		if (!media->ringFill) {
			if (media->audioDone) {
				break;
			}
			if (tries >= 40) {
				// Something is holding up the disk. Silence is better than stopping the game.
				memset(&samples[done * 2], 0, (count - done) * 2 * sizeof(*samples));
				done = count;
				break;
			}
			++tries;
			// The decoder can be waiting for room
			ConditionWake(&media->cond);
			ConditionWaitTimed(&media->cond, &media->mutex, 25);
			continue;
		}
		tries = 0;
		size_t n = media->ringFill < count - done ? media->ringFill : count - done;
		if (n > media->ringSize - media->ringRead) {
			n = media->ringSize - media->ringRead;
		}
		memcpy(&samples[done * 2], &media->ring[media->ringRead * 2], n * 2 * sizeof(*samples));
		media->ringRead = (media->ringRead + n) % media->ringSize;
		media->ringFill -= n;
		done += n;
	}
	ConditionWake(&media->cond);
	MutexUnlock(&media->mutex);
	return done;
}

const struct mMixPicture* mMixMediaPicture(struct mMixMedia* media, double time, bool* ended) {
	const struct mMixPicture* picture = NULL;
	MutexLock(&media->mutex);
	while (media->pictureFill > media->pictureHeld) {
		int next = (media->pictureRead + media->pictureHeld) % PICTURES;
		if (media->pictures[next].time > time) {
			break;
		}
		media->pictureRead = next;
		media->pictureFill -= media->pictureHeld;
		media->pictureHeld = true;
		picture = &media->pictures[next];
	}
	if (ended) {
		*ended = media->videoDone && media->pictureFill == media->pictureHeld && time >= media->pictureEnd;
	}
	ConditionWake(&media->cond);
	MutexUnlock(&media->mutex);
	return picture;
}

bool mMixSoundLoad(struct mMixSound* sound, const char* path, double maxSeconds) {
	memset(sound, 0, sizeof(*sound));
	struct mMixMediaOptions options = { .loopStart = -1, .loopEnd = -1 };
	struct mMixMedia* media = mMixMediaOpen(path, &options);
	if (!media) {
		return false;
	}
	mMixMediaWait(media);
	sound->rate = media->rate;
	bool ok = !mMixMediaFailed(media) && sound->rate && media->duration <= maxSeconds;
	size_t most = maxSeconds * sound->rate;
	size_t room = 0;
	while (ok) {
		if (sound->count + 4096 > room) {
			room = room ? room * 2 : 16384;
			int16_t* samples = realloc(sound->samples, room * 2 * sizeof(*samples));
			if (!samples) {
				ok = false;
				break;
			}
			sound->samples = samples;
		}
		size_t n = mMixMediaRead(media, &sound->samples[sound->count * 2], 4096);
		sound->count += n;
		if (sound->count > most) {
			ok = false;
		}
		if (n < 4096) {
			break;
		}
	}
	mMixMediaClose(media);
	if (!ok || !sound->count) {
		mMixSoundDeinit(sound);
		return false;
	}
	return true;
}
#else
bool mMixMediaSupported(void) {
	return false;
}

struct mMixMedia* mMixMediaOpen(const char* path, const struct mMixMediaOptions* options) {
	UNUSED(path);
	UNUSED(options);
	return NULL;
}

void mMixMediaClose(struct mMixMedia* media) {
	UNUSED(media);
}

bool mMixMediaReady(struct mMixMedia* media) {
	UNUSED(media);
	return true;
}

void mMixMediaWait(struct mMixMedia* media) {
	UNUSED(media);
}

bool mMixMediaFailed(struct mMixMedia* media) {
	UNUSED(media);
	return true;
}

unsigned mMixMediaRate(const struct mMixMedia* media) {
	UNUSED(media);
	return 0;
}

double mMixMediaDuration(const struct mMixMedia* media) {
	UNUSED(media);
	return 0;
}

size_t mMixMediaRead(struct mMixMedia* media, int16_t* samples, size_t count) {
	UNUSED(media);
	UNUSED(samples);
	UNUSED(count);
	return 0;
}

const struct mMixPicture* mMixMediaPicture(struct mMixMedia* media, double time, bool* ended) {
	UNUSED(media);
	UNUSED(time);
	if (ended) {
		*ended = true;
	}
	return NULL;
}

bool mMixSoundLoad(struct mMixSound* sound, const char* path, double maxSeconds) {
	UNUSED(path);
	UNUSED(maxSeconds);
	memset(sound, 0, sizeof(*sound));
	return false;
}
#endif

void mMixSoundDeinit(struct mMixSound* sound) {
	free(sound->samples);
	memset(sound, 0, sizeof(*sound));
}
