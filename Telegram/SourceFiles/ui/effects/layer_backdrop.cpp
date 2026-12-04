/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ui/effects/layer_backdrop.h"

#include "ui/image/image_prepare.h"
#include "ui/layers/layer_widget.h"
#include "ui/widgets/shadow.h"
#include "ui/cached_special_layer_shadow_corners.h"
#include "ui/rp_widget.h"
#include "ui/ui_utility.h"

#include "styles/style_layers.h"

#include <QtGui/QGuiApplication>

namespace Ui {
namespace {

constexpr auto kCacheBackgroundFastTimeout = crl::time(200);
constexpr auto kCachePanelTimeout = crl::time(50);
constexpr auto kCachePanelResizeTimeout = crl::time(150);
constexpr auto kCacheBackgroundFullTimeout = crl::time(1000);
constexpr auto kFadeBackgroundDuration = crl::time(200);

auto CapturingDepth = 0;

// Thread: Main.
[[nodiscard]] bool IsNightMode() {
	return (st::windowBg->c.lightnessF() < 0.5);
}

[[nodiscard]] QColor OverlayColor(int alpha) {
	return QColor(16, 16, 16, alpha);
}

[[nodiscard]] QImage ProcessBackground(
		QImage image,
		int alpha,
		int scale,
		std::optional<int> panelStrength = std::nullopt) {
	const auto size = image.size();
	auto p = QPainter(&image);
	p.fillRect(
		QRect(QPoint(), image.size() / image.devicePixelRatio()),
		OverlayColor(alpha));
	p.end();
	const auto smallSize = (size / scale).expandedTo(QSize(1, 1));
	const auto maxPanelRadius = std::min({
		36,
		smallSize.width() - 1,
		smallSize.height() - 1,
	});
	const auto radius = panelStrength
		? std::min(maxPanelRadius, std::max(
			1,
			(maxPanelRadius * *panelStrength + 75) / 150))
		: 24;
	return Images::DitherImage(
		Images::BlurLargeImage(
			std::move(image).scaled(
				smallSize,
				Qt::IgnoreAspectRatio,
				Qt::SmoothTransformation),
			radius).scaled(
				size,
				Qt::IgnoreAspectRatio,
				Qt::SmoothTransformation));
}

// WHY: the stack's private BackgroundWidget also shadows the hidden view's
// box and offers no way to skip it, so its paint with no current layer is
// repeated here.
void PaintSpecialLayerBackground(QPainter &p, QRect outer, QRect box) {
	auto sides = RectPart::Left | RectPart::Right;
	const auto topCorners = (box.y() > 0);
	const auto bottomCorners = (box.y() + box.height() < outer.height());
	if (topCorners) {
		sides |= RectPart::Top;
	}
	if (bottomCorners) {
		sides |= RectPart::Bottom;
	}
	const auto clip = topCorners || bottomCorners;
	if (clip) {
		p.save();
		p.setClipRegion(QRegion(outer)
			- box.marginsRemoved({ st::boxRadius, 0, st::boxRadius, 0 })
			- box.marginsRemoved({ 0, st::boxRadius, 0, st::boxRadius }),
			Qt::IntersectClip);
	}
	Shadow::paint(
		p,
		box,
		outer.width(),
		st::boxRoundShadow,
		SpecialLayerShadowCorners(),
		sides);
	if (clip) {
		p.restore();
	}
	p.fillRect(outer, st::layerBg);
}

[[nodiscard]] std::vector<QPointer<QWidget>> DirectChildren(
		not_null<QWidget*> parent) {
	auto result = std::vector<QPointer<QWidget>>();
	for (const auto child : parent->children()) {
		const auto widget = qobject_cast<QWidget*>(child);
		if (widget) {
			result.emplace_back(widget);
		}
	}
	return result;
}

void RenderPart(
		QPainter &p,
		not_null<QWidget*> widget,
		QPoint position,
		QRect region,
		QPoint origin) {
	const auto rect = region.intersected({ position, widget->size() });
	auto part = QRegion(rect.translated(-position));
	const auto mask = widget->mask();
	if (!mask.isEmpty()) {
		part &= mask;
	}
	if (part.isEmpty() || !widget->updatesEnabled()) {
		return;
	}
	// render() puts the top-left of the masked region at the offset.
	RenderWidget(
		p,
		widget,
		position + part.boundingRect().topLeft() - origin,
		part,
		QWidget::DrawChildren);
}

} // namespace

QRect PanelBlurSampleRect(QRect panel) {
	const auto margin = style::ConvertScale(32);
	return panel.adjusted(0, -margin, 0, margin);
}

QImage CaptureUnderLayer(
		not_null<LayerWidget*> layer,
		LayerWidget *underlying,
		Fn<void()> beforeRender) {
	const auto weak = QPointer<LayerWidget>(layer);
	auto stack = QPointer<QWidget>(layer->parentWidget());
	auto target = QPointer<QWidget>(stack ? stack->parentWidget() : nullptr);
	const auto special = QPointer<LayerWidget>(underlying);
	if (!target) {
		return QImage();
	}
	SendPendingMoveResizeEvents(target.data());
	if (!weak) {
		return QImage();
	}
	stack = weak->parentWidget();
	target = stack ? stack->parentWidget() : nullptr;
	if (!target) {
		return QImage();
	}
	if (beforeRender) {
		beforeRender();
	}
	if (!weak || !stack || !target) {
		return QImage();
	}
	const auto capture = QRect(
		stack->pos() + weak->pos(),
		weak->size());
	const auto origin = capture.topLeft();
	const auto ratio = style::DevicePixelRatio();
	auto image = QImage(
		capture.size() * ratio,
		QImage::Format_ARGB32_Premultiplied);
	image.setDevicePixelRatio(ratio);
	image.fill(Qt::transparent);
	++CapturingDepth;
	const auto restore = gsl::finally([] {
		--CapturingDepth;
	});
	auto p = QPainter(&image);
	RenderWidget(p, target.data(), QPoint(), capture, QWidget::IgnoreMask);
	const auto children = DirectChildren(target.data());
	for (const auto &child : children) {
		if (!child
			|| child->parentWidget() != target
			|| child->isHidden()
			|| child->isWindow()
			|| !child->updatesEnabled()) {
			continue;
		} else if (child != stack) {
			RenderPart(p, child.data(), child->pos(), capture, origin);
		} else if (special
			&& special->parentWidget() == stack
			&& !special->isHidden()
			&& !special->isWindow()
			&& special->updatesEnabled()) {
			p.save();
			p.translate(stack->pos() - origin);
			PaintSpecialLayerBackground(
				p,
				stack->rect(),
				special->geometry());
			p.restore();
			RenderPart(
				p,
				special.data(),
				stack->pos() + special->pos(),
				capture.intersected(stack->geometry()),
				origin);
		}
	}
	p.end();
	return image;
}

bool CapturingUnderLayer() {
	return (CapturingDepth > 0);
}

LayerBackdrop::LayerBackdrop(
	not_null<RpWidget*> owner,
	Fn<QImage()> capture,
	Fn<int(bool night)> overlayAlpha,
	Mode mode)
: _owner(owner)
, _capture(std::move(capture))
, _overlayAlpha(std::move(overlayAlpha))
, _mode(mode)
, _timer([=] { checkCache(); }) {
	_owner->sizeValue(
	) | rpl::on_next([=](QSize size) {
		if (_mode == Mode::Layer) {
			checkStale();
		} else if (_panelStrength && _owner->isVisible() && !size.isEmpty()) {
			_timer.callOnce(kCachePanelResizeTimeout);
		}
	}, _lifetime);

	style::PaletteChanged(
	) | rpl::on_next([=] {
		invalidate();
	}, _lifetime);
}

void LayerBackdrop::start() {
	if (_mode == Mode::Panel) {
		checkStale();
	} else {
		start(_capture());
	}
}

void LayerBackdrop::start(QImage image) {
	if (image.isNull()) {
		return;
	}
	_fade.stop();
	_timer.cancel();
	_back = QImage();
	_next = QImage();
	const auto night = IsNightMode();
	_night = night;
	_readyGeneration = ++_generation;
	_image = ProcessBackground(
		std::move(image),
		_overlayAlpha(night),
		style::ConvertScale(4));
}

bool LayerBackdrop::started() const {
	return !_image.isNull()
		&& (_mode == Mode::Layer
			|| _image.size() == _owner->size() * style::DevicePixelRatio());
}

void LayerBackdrop::invalidate() {
	++_generation;
	checkStale();
}

void LayerBackdrop::setPanelStrength(int strength) {
	Expects(_mode == Mode::Panel);
	if (_panelStrength == strength) {
		return;
	}
	_panelStrength = strength;
	_image = QImage();
	if (!strength) {
		_timer.cancel();
	}
	invalidate();
	_owner->update();
}

void LayerBackdrop::paint(QPainter &p) const {
	const auto target = _owner->rect();
	const auto faded = _fade.value(1.);
	if (faded < 1.) {
		const auto opacity = p.opacity();
		const auto shown = opacity * faded;
		// The painter's opacity applies once to the cross-faded pair.
		p.setOpacity(opacity * (1. - faded) / (1. - shown));
		p.drawImage(target, _back);
		if (faded > 0.) {
			p.setOpacity(shown);
			p.drawImage(target, _image);
		}
		p.setOpacity(opacity);
	} else {
		p.drawImage(target, _image);
	}
}

void LayerBackdrop::paintDim(QPainter &p, float64 opacity) const {
	if (opacity <= 0.) {
		return;
	}
	const auto was = p.opacity();
	p.setOpacity(was * opacity);
	p.fillRect(_owner->rect(), OverlayColor(_overlayAlpha(IsNightMode())));
	p.setOpacity(was);
}

rpl::producer<> LayerBackdrop::changes() const {
	return _changes.events();
}

void LayerBackdrop::checkStale() {
	if (_mode == Mode::Layer) {
		if (!started()) {
			return;
		}
	} else if (!_panelStrength
		|| !_owner->isVisible()
		|| _owner->size().isEmpty()) {
		return;
	}
	const auto ratio = style::DevicePixelRatio();
	const auto &ready = _next.isNull() ? _image : _next;
	if (ready.size() == _owner->size() * ratio
		&& _night == IsNightMode()
		&& _readyGeneration == _generation) {
		_timer.cancel();
	} else if (!_caching && !_timer.isActive()) {
		_lastAreaChangeTime = crl::now();
		_timer.callOnce((_mode == Mode::Panel)
			? kCachePanelTimeout
			: kCacheBackgroundFastTimeout);
	}
}

void LayerBackdrop::checkCache() {
	if (_caching || _timer.isActive()) {
		return;
	} else if (_mode == Mode::Panel
		&& (!_panelStrength
			|| !_owner->isVisible()
			|| _owner->size().isEmpty())) {
		return;
	}
	const auto now = crl::now();
	if (_mode == Mode::Layer
		&& now - _lastAreaChangeTime < kCacheBackgroundFullTimeout
		&& QGuiApplication::mouseButtons() != 0) {
		_timer.callOnce(kCacheBackgroundFastTimeout);
		return;
	}
	cache();
}

void LayerBackdrop::cache() {
	_caching = true;
	const auto weak = base::make_weak(this);
	const auto night = IsNightMode();
	const auto alpha = _overlayAlpha(night);
	const auto scale = style::ConvertScale(4);
	const auto generation = _generation;
	const auto strength = (_mode == Mode::Panel)
		? std::make_optional(_panelStrength)
		: std::nullopt;
	auto image = _capture();
	if (image.isNull()) {
		_caching = false;
		return;
	}
	const auto ratio = image.devicePixelRatio();
	const auto panelSize = _owner->size() * ratio;
	const auto padded = strength
		&& image.size() == PanelBlurSampleRect(_owner->rect()).size() * ratio;
	crl::async([=, image = std::move(image)]() mutable {
		auto result = ProcessBackground(std::move(image), alpha, scale, strength);
		if (padded) {
			result = result.copy(QRect(
				QPoint(0, (result.height() - panelSize.height()) / 2),
				panelSize));
		}
		crl::on_main([=, result = std::move(result)]() mutable {
			if (const auto strong = weak.get()) {
				strong->ready(
					std::move(result),
					night,
					generation,
					strength.value_or(0));
			}
		});
	});
}

void LayerBackdrop::ready(
		QImage image,
		bool night,
		int generation,
		int strength) {
	_caching = false;

	const auto required = _owner->size() * style::DevicePixelRatio();
	if (_mode == Mode::Panel) {
		if (_panelStrength
			&& strength == _panelStrength
			&& image.size() == required
			&& night == IsNightMode()) {
			_image = std::move(image);
			_night = night;
			_readyGeneration = generation;
			_owner->update();
			checkStale();
			_changes.fire({});
		} else {
			checkStale();
		}
		return;
	}
	if (image.size() == required
		&& night == IsNightMode()
		&& generation == _generation) {
		_next = std::move(image);
		_night = night;
		_readyGeneration = generation;
		if (!_fade.animating()) {
			startFade();
		}
		_owner->update();
		_changes.fire({});
	} else if (_image.size() != required) {
		_timer.callOnce(kCacheBackgroundFastTimeout);
	} else {
		checkStale();
	}
}

void LayerBackdrop::startFade() {
	if (_next.isNull()) {
		return;
	}
	_back = std::move(_image);
	_image = base::take(_next);
	_fade.start([=] {
		_owner->update();
		_changes.fire({});
		if (!_fade.animating()) {
			_back = QImage();
			startFade();
		}
	}, 0., 1., kFadeBackgroundDuration);
}

} // namespace Ui
