/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#pragma once

#include <QImage>
#include <QMutex>
#include <QRect>

#include <array>

#include <mgba/feature/video-backend.h>

class QPainter;

namespace QGBA {

// What a mix (doc/mixes.md) draws over a match's picture. The mix changes it on the thread of
// the match, and the window paints it.
class MixLayers {
public:
	MixLayers();
	MixLayers(const MixLayers&) = delete;
	MixLayers& operator=(const MixLayers&) = delete;

	VideoBackend* backend() { return &m_backend; }
	void clear();

	// picture is where the game's picture is, and scale its pixels' size
	void paint(QPainter*, const QRect& area, const QRect& picture, qreal scale) const;

private:
	mutable QMutex m_lock;
	VideoBackend m_backend{};
	std::array<QImage, VIDEO_LAYER_MAX> m_images;
	std::array<QRect, VIDEO_LAYER_MAX> m_dims;
};

}
