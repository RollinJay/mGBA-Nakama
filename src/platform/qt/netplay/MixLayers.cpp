/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "MixLayers.h"

#include <QPainter>

using namespace QGBA;

MixLayers::MixLayers() {
	m_backend.user = this;
	m_backend.init = [](VideoBackend*, WHandle) {};
	m_backend.deinit = [](VideoBackend*) {};
	m_backend.swap = [](VideoBackend*) {};
	m_backend.clear = [](VideoBackend*) {};
	m_backend.drawFrame = [](VideoBackend*) {};
	m_backend.contextResized = [](VideoBackend*, unsigned, unsigned, unsigned, unsigned) {};
	m_backend.setLayerDimensions = [](VideoBackend* v, enum VideoLayer layer, const mRectangle* dims) {
		MixLayers* self = static_cast<MixLayers*>(v->user);
		QMutexLocker locker(&self->m_lock);
		self->m_dims[layer] = QRect(dims->x, dims->y, dims->width, dims->height);
	};
	m_backend.layerDimensions = [](const VideoBackend* v, enum VideoLayer layer, mRectangle* dims) {
		const MixLayers* self = static_cast<const MixLayers*>(v->user);
		QMutexLocker locker(&self->m_lock);
		const QRect& rect = self->m_dims[layer];
		*dims = { rect.x(), rect.y(), rect.width(), rect.height() };
	};
	m_backend.setImageSize = [](VideoBackend* v, enum VideoLayer layer, int width, int height) {
		MixLayers* self = static_cast<MixLayers*>(v->user);
		QMutexLocker locker(&self->m_lock);
		self->m_images[layer] = QImage(width, height, QImage::Format_RGBA8888);
		self->m_images[layer].fill(Qt::transparent);
	};
	m_backend.imageSize = [](VideoBackend* v, enum VideoLayer layer, int* width, int* height) {
		MixLayers* self = static_cast<MixLayers*>(v->user);
		QMutexLocker locker(&self->m_lock);
		*width = self->m_images[layer].width();
		*height = self->m_images[layer].height();
	};
	m_backend.setImage = [](VideoBackend* v, enum VideoLayer layer, const void* pixels) {
		MixLayers* self = static_cast<MixLayers*>(v->user);
		QMutexLocker locker(&self->m_lock);
		QImage& image = self->m_images[layer];
		if (!image.isNull()) {
			image = QImage(static_cast<const uchar*>(pixels), image.width(), image.height(), image.width() * 4, QImage::Format_RGBA8888).copy();
		}
	};
}

void MixLayers::clear() {
	QMutexLocker locker(&m_lock);
	m_images.fill(QImage());
	m_dims.fill(QRect());
}

void MixLayers::paint(QPainter* painter, const QRect& area, const QRect& picture, qreal scale) const {
	QMutexLocker locker(&m_lock);
	painter->save();
	painter->setClipRect(area);
	for (int i = VIDEO_LAYER_OVERLAY0; i < VIDEO_LAYER_MAX; ++i) {
		const QImage& image = m_images[i];
		const QRect& dims = m_dims[i];
		if (image.isNull() || dims.width() <= 0 || dims.height() <= 0) {
			continue;
		}
		painter->setRenderHint(QPainter::SmoothPixmapTransform, scale < 1 || i >= VIDEO_LAYER_FIRST_HD);
		if (i == VIDEO_LAYER_MOVIE) {
			mSize size{ image.width(), image.height() };
			mRectangle fit;
			VideoBackendFitImage(&size, area.width(), area.height(), &fit);
			painter->fillRect(area, Qt::black);
			painter->drawImage(QRect(area.x() + fit.x, area.y() + fit.y, fit.width, fit.height), image);
			continue;
		}
		QRectF target(picture.x() + dims.x() * scale, picture.y() + dims.y() * scale, dims.width() * scale, dims.height() * scale);
		painter->drawImage(target, image);
	}
	painter->restore();
}
