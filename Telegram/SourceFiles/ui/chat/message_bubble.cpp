/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ui/chat/message_bubble.h"

#include "ui/cached_round_corners.h"
#include "ui/color_contrast.h"
#include "ui/painter.h"
#include "ui/image/image_prepare.h"
#include "ui/chat/chat_style.h"
#include "ui/chat/torn_edge.h"
#include "styles/style_chat.h"
#include "styles/style_chat_style.h"

#include <QtGui/QPainterPath>
#include <QtGui/QPainterPathStroker>

namespace Ui {
namespace {

using Corner = BubbleCornerRounding;

[[nodiscard]] bool UsePatternBubble(const SimpleBubble &args) {
	return !args.selected
		&& args.outbg
		&& args.pattern
		&& !args.patternViewport.isEmpty()
		&& !args.pattern->pixmap.size().isEmpty();
}

[[nodiscard]] float64 PatternBubbleOpacity(
		const SimpleBubble &args,
		float64 wasOpacity) {
	return args.st->msgOutBg()->c.alphaF() * wasOpacity;
}

void PaintBubblePiece(
		QPainter &p,
		const SimpleBubble &args,
		QRect geometry,
		bool fromTop,
		bool tillBottom) {
	auto simple = args;
	simple.geometry = geometry;
	if (!fromTop) {
		simple.rounding.topLeft
			= simple.rounding.topRight
			= Corner::None;
	}
	if (!tillBottom) {
		simple.rounding.bottomLeft
			= simple.rounding.bottomRight
			= Corner::None;
		simple.shadowed = false;
	}
	PaintBubble(p, simple);
}

void PaintBubblePiece(
		QPainter &p,
		const SimpleBubble &args,
		QRect geometry,
		bool selected,
		bool fromTop,
		bool tillBottom) {
	auto simple = args;
	simple.selected = selected;
	PaintBubblePiece(p, simple, geometry, fromTop, tillBottom);
}

template <
	typename FillBg, // fillBg(QRect rect)
	typename FillSh, // fillSh(QRect rect)
	typename FillCorner, // fillCorner(int x, int y, int index, Corner size)
	typename PaintTail> // paintTail(QPoint bottomPosition) -> tailWidth
void PaintBubbleGeneric(
		const SimpleBubble &args,
		FillBg &&fillBg,
		FillSh &&fillSh,
		FillCorner &&fillCorner,
		PaintTail &&paintTail) {
	using namespace Images;

	const auto topLeft = args.rounding.topLeft;
	const auto topRight = args.rounding.topRight;
	const auto bottomWithTailLeft = args.rounding.bottomLeft;
	const auto bottomWithTailRight = args.rounding.bottomRight;
	if (topLeft == Corner::None
		&& topRight == Corner::None
		&& bottomWithTailLeft == Corner::None
		&& bottomWithTailRight == Corner::None) {
		fillBg(args.geometry);
		return;
	}
	const auto bottomLeft = (bottomWithTailLeft == Corner::Tail)
		? Corner::None
		: bottomWithTailLeft;
	const auto bottomRight = (bottomWithTailRight == Corner::Tail)
		? Corner::None
		: bottomWithTailRight;
	const auto rect = args.geometry;
	const auto small = BubbleRadiusSmall();
	const auto large = BubbleRadiusLarge();
	const auto cornerSize = [&](Corner corner) {
		return (corner == Corner::Large)
			? large
			: (corner == Corner::Small)
			? small
			: 0;
	};
	const auto verticalSkip = [&](Corner left, Corner right) {
		return std::max(cornerSize(left), cornerSize(right));
	};
	const auto top = verticalSkip(topLeft, topRight);
	const auto bottom = verticalSkip(bottomLeft, bottomRight);
	if (top) {
		const auto left = cornerSize(topLeft);
		const auto right = cornerSize(topRight);
		if (left) {
			fillCorner(rect.left(), rect.top(), kTopLeft, topLeft);
			if (const auto add = top - left) {
				fillBg({ rect.left(), rect.top() + left, left, add });
			}
		}
		if (const auto fill = rect.width() - left - right; fill > 0) {
			fillBg({ rect.left() + left, rect.top(), fill, top });
		}
		if (right) {
			fillCorner(
				rect.left() + rect.width() - right,
				rect.top(),
				kTopRight,
				topRight);
			if (const auto add = top - right) {
				fillBg({
					rect.left() + rect.width() - right,
					rect.top() + right,
					right,
					add,
				});
			}
		}
	}
	if (const auto fill = rect.height() - top - bottom; fill > 0) {
		fillBg({ rect.left(), rect.top() + top, rect.width(), fill });
	}
	if (bottom) {
		const auto left = cornerSize(bottomLeft);
		const auto right = cornerSize(bottomRight);
		if (left) {
			fillCorner(
				rect.left(),
				rect.top() + rect.height() - left,
				kBottomLeft,
				bottomLeft);
			if (const auto add = bottom - left) {
				fillBg({
					rect.left(),
					rect.top() + rect.height() - bottom,
					left,
					add,
				});
			}
		}
		if (const auto fill = rect.width() - left - right; fill > 0) {
			fillBg({
				rect.left() + left,
				rect.top() + rect.height() - bottom,
				fill,
				bottom,
			});
		}
		if (right) {
			fillCorner(
				rect.left() + rect.width() - right,
				rect.top() + rect.height() - right,
				kBottomRight,
				bottomRight);
			if (const auto add = bottom - right) {
				fillBg({
					rect.left() + rect.width() - right,
					rect.top() + rect.height() - bottom,
					right,
					add,
				});
			}
		}
	}
	const auto leftTail = (bottomWithTailLeft == Corner::Tail)
		? paintTail({ rect.x(), rect.y() + rect.height() })
		: 0;
	const auto rightTail = (bottomWithTailRight == Corner::Tail)
		? paintTail({ rect.x() + rect.width(), rect.y() + rect.height() })
		: 0;
	if (!args.shadowed) {
		return;
	}
	const auto shLeft = rect.x() + cornerSize(bottomLeft) - leftTail;
	const auto shWidth = rect.x()
		+ rect.width()
		- cornerSize(bottomRight)
		+ rightTail
		- shLeft;
	if (shWidth > 0) {
		fillSh({ shLeft, rect.y() + rect.height(), shWidth, st::msgShadow });
	}
}

void PaintPatternBubble(QPainter &p, const SimpleBubble &args) {
	const auto wasOpacity = p.opacity();
	const auto opacity = PatternBubbleOpacity(args, wasOpacity);
	const auto shadowOpacity = opacity * args.st->msgOutShadow()->c.alphaF();
	const auto pattern = args.pattern;
	const auto &tail = (args.rounding.bottomRight == Corner::Tail)
		? pattern->tailRight
		: pattern->tailLeft;
	const auto tailShift = (args.rounding.bottomRight == Corner::Tail
		? QPoint(0, tail.height())
		: QPoint(tail.width(), tail.height())) / int(tail.devicePixelRatio());
	const auto fillBg = [&](const QRect &rect) {
		const auto fill = rect.intersected(args.patternViewport);
		if (!fill.isEmpty()) {
			PaintPatternBubblePart(
				p,
				args.patternViewport,
				pattern->pixmap,
				fill);
		}
	};
	const auto fillSh = [&](const QRect &rect) {
		p.setOpacity(shadowOpacity);
		fillBg(rect);
		p.setOpacity(opacity);
	};
	const auto fillPattern = [&](
			int x,
			int y,
			const QImage &mask,
			QImage &cache) {
		PaintPatternBubblePart(
			p,
			args.patternViewport,
			pattern->pixmap,
			QRect(QPoint(x, y), mask.size() / int(mask.devicePixelRatio())),
			mask,
			cache);
	};
	const auto fillCorner = [&](int x, int y, int index, Corner size) {
		auto &corner = (size == Corner::Large)
			? pattern->cornersLarge[index]
			: pattern->cornersSmall[index];
		auto &cache = (size == Corner::Large)
			? (index < 2
				? pattern->cornerTopLargeCache
				: pattern->cornerBottomLargeCache)
			: (index < 2
				? pattern->cornerTopSmallCache
				: pattern->cornerBottomSmallCache);
		fillPattern(x, y, corner, cache);
	};
	const auto paintTail = [&](QPoint bottomPosition) {
		const auto position = bottomPosition - tailShift;
		fillPattern(position.x(), position.y(), tail, pattern->tailCache);
		return tail.width() / int(tail.devicePixelRatio());
	};

	p.setOpacity(opacity);
	PaintBubbleGeneric(args, fillBg, fillSh, fillCorner, paintTail);
	p.setOpacity(wasOpacity);
}

void PaintSolidBubble(QPainter &p, const SimpleBubble &args) {
	const auto &st = args.st->messageStyle(args.outbg, args.selected);
	const auto &bg = st.msgBg;
	const auto sh = (args.rounding.bottomRight == Corner::None)
		? nullptr
		: &st.msgShadow;
	const auto &tail = (args.rounding.bottomRight == Corner::Tail)
		? st.tailRight
		: st.tailLeft;
	const auto tailShift = (args.rounding.bottomRight == Corner::Tail)
		? QPoint(0, tail.height())
		: QPoint(tail.width(), tail.height());

	PaintBubbleGeneric(args, [&](const QRect &rect) {
		p.fillRect(rect, bg);
	}, [&](const QRect &rect) {
		p.fillRect(rect, *sh);
	}, [&](int x, int y, int index, Corner size) {
		auto &corners = (size == Corner::Large)
			? st.msgBgCornersLarge
			: st.msgBgCornersSmall;
		p.drawPixmap(x, y, corners.p[index]);
	}, [&](const QPoint &bottomPosition) {
		tail.paint(p, bottomPosition - tailShift, args.outerWidth);
		return tail.width();
	});
}

} // namespace

std::unique_ptr<BubblePattern> PrepareBubblePattern(
		not_null<const style::palette*> st) {
	auto result = std::make_unique<Ui::BubblePattern>();
	result->cornersSmall = Images::CornersMask(BubbleRadiusSmall());
	result->cornersLarge = Images::CornersMask(BubbleRadiusLarge());
	const auto addShadow = [&](QImage &bottomCorner) {
		auto result = QImage(
			bottomCorner.width(),
			(bottomCorner.height()
				+ st::msgShadow * int(bottomCorner.devicePixelRatio())),
			QImage::Format_ARGB32_Premultiplied);
		result.fill(Qt::transparent);
		result.setDevicePixelRatio(bottomCorner.devicePixelRatio());
		auto p = QPainter(&result);
		p.setOpacity(st->msgInShadow()->c.alphaF());
		p.drawImage(0, st::msgShadow, bottomCorner);
		p.setOpacity(1.);
		p.drawImage(0, 0, bottomCorner);
		p.end();

		bottomCorner = std::move(result);
	};
	addShadow(result->cornersSmall[2]);
	addShadow(result->cornersSmall[3]);
	result->cornerTopSmallCache = QImage(
		result->cornersSmall[0].size(),
		QImage::Format_ARGB32_Premultiplied);
	result->cornerTopLargeCache = QImage(
		result->cornersLarge[0].size(),
		QImage::Format_ARGB32_Premultiplied);
	result->cornerBottomSmallCache = QImage(
		result->cornersSmall[2].size(),
		QImage::Format_ARGB32_Premultiplied);
	result->cornerBottomLargeCache = QImage(
		result->cornersLarge[2].size(),
		QImage::Format_ARGB32_Premultiplied);
	return result;
}

void FinishBubblePatternOnMain(not_null<BubblePattern*> pattern) {
	pattern->tailLeft = st::historyBubbleTailOutLeft.instance(Qt::white);
	pattern->tailRight = st::historyBubbleTailOutRight.instance(Qt::white);
	pattern->tailCache = QImage(
		pattern->tailLeft.size(),
		QImage::Format_ARGB32_Premultiplied);
}

QImage PrepareGlassWallpaper(QImage image, int blur, int saturation) {
	if (image.isNull()) {
		return image;
	}
	image = std::move(image).convertToFormat(QImage::Format_RGB32);
	if (saturation != 100) {
		for (auto y = 0; y != image.height(); ++y) {
			auto pixels = reinterpret_cast<QRgb*>(image.scanLine(y));
			for (auto x = 0; x != image.width(); ++x) {
				const auto pixel = pixels[x];
				const auto gray = qGray(pixel);
				const auto adjust = [&](int color) {
					return std::clamp(gray + ((color - gray) * saturation) / 100,
						0, 255);
				};
				pixels[x] = qRgb(
					adjust(qRed(pixel)),
					adjust(qGreen(pixel)),
					adjust(qBlue(pixel)));
			}
		}
	}
	const auto radius = std::min(
		std::min(image.width(), image.height()) - 1,
		(blur > 0) ? std::max(1, blur / 4) : 0);
	return (radius > 0)
		? Images::BlurLargeImage(std::move(image), radius)
		: std::move(image);
}

void PaintGlassBubble(QPainter &p, const GlassBubble &args) {
	const auto rect = QRectF(args.geometry).adjusted(0.5, 0.5, -0.5, -0.5);
	if (rect.isEmpty()) {
		return;
	}
	const auto limit = std::min(rect.width(), rect.height()) / 2.;
	const auto radius = [&](Corner corner) {
		return std::min(limit, qreal((corner == Corner::Large)
			? BubbleRadiusLarge()
			: (corner == Corner::Small || corner == Corner::Tail)
			? BubbleRadiusSmall()
			: 0));
	};
	const auto tl = radius(args.rounding.topLeft);
	const auto tr = radius(args.rounding.topRight);
	const auto br = radius(args.rounding.bottomRight);
	const auto bl = radius(args.rounding.bottomLeft);
	const auto l = rect.left();
	const auto t = rect.top();
	const auto r = rect.right();
	const auto b = rect.bottom();

	auto path = QPainterPath();
	path.moveTo(l + tl, t);
	path.lineTo(r - tr, t);
	path.quadTo(r, t, r, t + tr);
	path.lineTo(r, b - br);
	path.quadTo(r, b, r - br, b);
	path.lineTo(l + bl, b);
	path.quadTo(l, b, l, b - bl);
	path.lineTo(l, t + tl);
	path.quadTo(l, t, l + tl, t);
	path.closeSubpath();

	auto tint = args.tint;
	const auto lightText = (args.text.lightnessF() > 0.5);
	const auto worst = lightText ? 255 : 0;
	const auto extreme = lightText ? QColor(Qt::black) : QColor(Qt::white);
	if (CountContrast(args.text, tint) < 4.5) {
		tint = extreme;
	}
	for (auto opacity = std::clamp(args.opacity, 0, 100);;) {
		const auto mix = [&](int channel) {
			return (channel * opacity + worst * (100 - opacity)) / 100;
		};
		const auto blended = QColor(
			mix(tint.red()), mix(tint.green()), mix(tint.blue()));
		if (opacity == 100 || CountContrast(args.text, blended) >= 4.5) {
			tint.setAlpha((opacity * 255) / 100);
			break;
		}
		opacity = std::min(100, opacity + 8);
	}

	p.save();
	auto hq = PainterHighQualityEnabler(p);
	const auto rimPath = [&](qreal depth) {
		auto stroker = QPainterPathStroker();
		stroker.setWidth(2. * depth);
		stroker.setJoinStyle(Qt::RoundJoin);
		return stroker.createStroke(path);
	};
	const auto edgeWidth = std::min<qreal>(style::ConvertScale(8), limit / 2.);
	const auto highlight = std::clamp(args.highlight, 0, 100) / 100.;
	if (!args.rimOnly && !args.wallpaper.isNull() && !args.viewport.isEmpty()) {
		const auto viewport = QRectF(args.viewport);
		const auto target = rect.intersected(viewport);
		if (!target.isEmpty()) {
			const auto paintSample = [&](const QImage &image, qreal inset) {
				const auto xRatio = 1. - 2. * inset / rect.width();
				const auto yRatio = 1. - 2. * inset / rect.height();
				const auto center = rect.center();
				const auto sample = QRectF(
					QPointF(
						center.x() + (target.left() - center.x()) * xRatio,
						center.y() + (target.top() - center.y()) * yRatio),
					QSizeF(target.width() * xRatio, target.height() * yRatio));
				const auto sx = image.width() / viewport.width();
				const auto sy = image.height() / viewport.height();
				p.drawImage(target, image, QRectF(
					(sample.x() - viewport.x()) * sx,
					(sample.y() - viewport.y()) * sy,
					sample.width() * sx,
					sample.height() * sy));
			};
			p.save();
			p.setClipPath(path, Qt::IntersectClip);
			paintSample(args.wallpaper, 0.);
			if (highlight > 0. && edgeWidth > 0.) {
				const auto &sharp = (args.rimWallpaper && !args.rimWallpaper->isNull())
					? *args.rimWallpaper
					: args.wallpaper;
				// Refraction increases as the surface bends toward its edge.
				p.setOpacity(p.opacity() * (.28 + .62 * highlight));
				for (const auto depth : { 1., .64, .30 }) {
					p.save();
					p.setClipPath(rimPath(edgeWidth * depth), Qt::IntersectClip);
					paintSample(sharp, edgeWidth * (1.45 - depth) * highlight);
					p.restore();
				}
			}
			p.restore();
		}
	}
	if (!args.rimOnly) {
		p.fillPath(path, tint);
	}

	if (highlight > 0. && edgeWidth > 0.) {
		const auto alpha = int(highlight * 96);
		auto reflection = QLinearGradient(rect.topLeft(), rect.bottomRight());
		reflection.setColorAt(0., QColor(255, 255, 255, alpha));
		reflection.setColorAt(.34, QColor(255, 255, 255, 8));
		reflection.setColorAt(.68, QColor(20, 32, 52, alpha / 3));
		reflection.setColorAt(1., QColor(255, 255, 255, alpha / 2));
		p.save();
		p.setClipPath(path, Qt::IntersectClip);
		p.fillPath(rimPath(edgeWidth * .42), reflection);
		p.restore();
	}

	if (args.outline && !args.highlight) {
		p.strokePath(path, QPen(QColor(255, 255, 255, 40), 1.));
	} else if (args.outline) {
		const auto alpha = std::clamp(args.highlight, 0, 100);
		auto gradient = QLinearGradient(rect.topLeft(), rect.bottomRight());
		gradient.setColorAt(0., QColor(255, 255, 255, 32 + alpha));
		gradient.setColorAt(0.45, QColor(255, 255, 255, 22));
		gradient.setColorAt(0.72, QColor(0, 0, 0, 42));
		gradient.setColorAt(1., QColor(255, 255, 255, 25 + alpha / 2));
		p.strokePath(path, QPen(QBrush(gradient), 1.));
	}
	p.restore();
}

bool PaintMessageGlass(
		QPainter &p,
		const ChatPaintContext &context,
		QRect geometry,
		BubbleRounding rounding,
		QColor tint,
		QColor text,
		bool rimOnly) {
	const auto opacity = context.outbg ? context.glassOutTint : context.glassInTint;
	if (opacity < 0 || context.selected() || geometry.isEmpty()
		|| !geometry.intersects(context.clip)) {
		return false;
	}
	PaintGlassBubble(p, {
		.geometry = geometry,
		.rounding = rounding,
		.wallpaper = context.glassWallpaper.center,
		.viewport = context.glassViewport,
		.tint = tint,
		.text = text,
		.opacity = opacity,
		.highlight = context.glassHighlight,
		.outline = context.glassOutline,
		.rimWallpaper = &context.glassWallpaper.rim,
		.rimOnly = rimOnly,
	});
	return true;
}

void PaintBubble(QPainter &p, const SimpleBubble &args) {
	if (UsePatternBubble(args)) {
		PaintPatternBubble(p, args);
	} else {
		PaintSolidBubble(p, args);
	}
}

void PaintBubble(QPainter &p, const ComplexBubble &args) {
	if (args.selection.empty()) {
		PaintBubble(p, args.simple);
		return;
	}
	const auto rect = args.simple.geometry;
	const auto left = rect.x();
	const auto width = rect.width();
	const auto top = rect.y();
	const auto bottom = top + rect.height();
	auto from = top;
	for (const auto &selected : args.selection) {
		if (selected.top > from) {
			PaintBubblePiece(
				p,
				args.simple,
				QRect(left, from, width, selected.top - from),
				false,
				(from <= top),
				false);
		}
		PaintBubblePiece(
			p,
			args.simple,
			QRect(left, selected.top, width, selected.height),
			true,
			(selected.top <= top),
			(selected.top + selected.height >= bottom));
		from = selected.top + selected.height;
	}
	if (from < bottom) {
		PaintBubblePiece(
			p,
			args.simple,
			QRect(left, from, width, bottom - from),
			false,
			false,
			true);
	}
}

void PaintBubble(QPainter &p, const BubbleWithGaps &args) {
	if (args.gaps.empty()) {
		PaintBubble(p, args.simple);
		return;
	}
	const auto rect = args.simple.geometry;
	const auto left = rect.x();
	const auto width = rect.width();
	const auto top = rect.y();
	const auto bottom = top + rect.height();
	const auto pattern = UsePatternBubble(args.simple);
	const auto paintStrip = [&](
			const QImage &mask,
			QImage &patternCache,
			QImage &solidCache,
			QColor &solidColor,
			int y) {
		const auto target = QRect(
			left,
			y,
			width,
			mask.height() / int(mask.devicePixelRatio()));
		if (pattern) {
			const auto wasOpacity = p.opacity();
			p.setOpacity(PatternBubbleOpacity(args.simple, wasOpacity));
			PaintPatternBubblePart(
				p,
				args.simple.patternViewport,
				args.simple.pattern->pixmap,
				target,
				mask,
				patternCache);
			p.setOpacity(wasOpacity);
		} else {
			const auto &st = args.simple.st->messageStyle(
				args.simple.outbg,
				args.simple.selected);
			const auto color = st.msgBg->c;
			if (solidCache.size() != mask.size() || solidColor != color) {
				if (solidCache.size() != mask.size()) {
					solidCache = QImage(
						mask.size(),
						QImage::Format_ARGB32_Premultiplied);
					solidCache.setDevicePixelRatio(mask.devicePixelRatio());
				}
				style::colorizeImage(mask, color, &solidCache);
				solidColor = color;
			}
			p.drawImage(target, solidCache);
		}
	};
	const auto torn = args.torn;
	const auto stripHeight = torn->maskTop.height()
		/ int(torn->maskTop.devicePixelRatio());
	auto from = top;
	for (const auto &gap : args.gaps) {
		const auto gapTop = gap.top;
		const auto gapBottom = gap.top + gap.height;
		if (gapTop > from) {
			PaintBubblePiece(
				p,
				args.simple,
				QRect(left, from, width, gapTop - from),
				(from <= top),
				false);
			paintStrip(
				torn->maskBottom,
				torn->patternCacheBottom,
				torn->solidCacheBottom,
				torn->solidColorBottom,
				gapTop);
		}
		if (gapBottom < bottom) {
			paintStrip(
				torn->maskTop,
				torn->patternCacheTop,
				torn->solidCacheTop,
				torn->solidColorTop,
				gapBottom - stripHeight);
		}
		from = gapBottom;
	}
	if (from < bottom) {
		PaintBubblePiece(
			p,
			args.simple,
			QRect(left, from, width, bottom - from),
			false,
			true);
	}
}

void PaintPatternBubblePart(
		QPainter &p,
		const QRect &viewport,
		const QPixmap &pixmap,
		const QRect &target) {
	const auto factor = pixmap.devicePixelRatio();
	if (viewport.size() * factor == pixmap.size()) {
		const auto fill = target.intersected(viewport);
		if (fill.isEmpty()) {
			return;
		}
		p.drawPixmap(fill, pixmap, QRect(
			(fill.topLeft() - viewport.topLeft()) * factor,
			fill.size() * factor));
	} else {
		const auto to = viewport;
		const auto from = QRect(QPoint(), pixmap.size());
		const auto deviceRect = QRect(
			QPoint(),
			QSize(p.device()->width(), p.device()->height()));
		const auto clip = (target != deviceRect);
		if (clip) {
			p.setClipRect(target);
		}
		p.drawPixmap(to, pixmap, from);
		if (clip) {
			p.setClipping(false);
		}
	}
}

void PaintPatternBubblePart(
		QPainter &p,
		const QRect &viewport,
		const QPixmap &pixmap,
		const QRect &target,
		const QImage &mask,
		QImage &cache) {
	Expects(mask.bytesPerLine() == mask.width() * 4);
	Expects(mask.format() == QImage::Format_ARGB32_Premultiplied);

	if (cache.size() != mask.size()) {
		cache = QImage(
			mask.size(),
			QImage::Format_ARGB32_Premultiplied);
	}
	cache.setDevicePixelRatio(mask.devicePixelRatio());
	Assert(cache.bytesPerLine() == cache.width() * 4);
	memcpy(cache.bits(), mask.constBits(), mask.sizeInBytes());

	auto q = QPainter(&cache);
	q.setCompositionMode(QPainter::CompositionMode_SourceIn);
	PaintPatternBubblePart(
		q,
		viewport.translated(-target.topLeft()),
		pixmap,
		QRect(QPoint(), cache.size() / int(cache.devicePixelRatio())));
	q.end();

	p.drawImage(target, cache);
}

void PaintPatternBubblePart(
		QPainter &p,
		const QRect &viewport,
		const QPixmap &pixmap,
		const QRect &target,
		Fn<void(QPainter&)> paintContent,
		QImage &cache) {
	Expects(paintContent != nullptr);

	const auto targetOrigin = target.topLeft();
	const auto targetSize = target.size();
	if (cache.size() != targetSize * style::DevicePixelRatio()) {
		cache = QImage(
			target.size() * style::DevicePixelRatio(),
			QImage::Format_ARGB32_Premultiplied);
		cache.setDevicePixelRatio(style::DevicePixelRatio());
	}
	cache.fill(Qt::transparent);
	auto q = QPainter(&cache);
	q.translate(-targetOrigin);
	paintContent(q);
	q.translate(targetOrigin);
	q.setCompositionMode(QPainter::CompositionMode_SourceIn);
	PaintPatternBubblePart(
		q,
		viewport.translated(-targetOrigin),
		pixmap,
		QRect(QPoint(), targetSize));
	q.end();

	p.drawImage(target, cache);
}

} // namespace Ui
