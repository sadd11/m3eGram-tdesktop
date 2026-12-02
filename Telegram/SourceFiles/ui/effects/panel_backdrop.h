/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "ui/effects/layer_backdrop.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/style/style_core.h"

namespace Ui {

// WafGram: owning wrapper around LayerBackdrop with a late-bound capture
// lambda, for the frosted-glass panels over the full-height message list.
class PanelBackdrop final {
public:
	explicit PanelBackdrop(rpl::producer<int> strengths = nullptr);

	// Binds the owner widget and the capture lambda (a null lambda clears
	// the backdrop). The lambda must return an image of exactly the owner
	// widget's size * devicePixelRatio (Format_ARGB32_Premultiplied, with
	// the device pixel ratio set), or a null image while it is not ready.
	void setCapture(not_null<RpWidget*> owner, Fn<QImage()> capture);
	void invalidate();

	// Schedules a refresh and returns whether the current size has a backdrop.
	[[nodiscard]] bool ensureStarted();
	[[nodiscard]] bool explicitlyDisabled() const;
	void paint(QPainter &p) const;

private:
	std::optional<Ui::LayerBackdrop> _backdrop;
	rpl::lifetime _geometryLifetime;
	Fn<QImage()> _capture;
	RpWidget *_createdFor = nullptr;
	int _strength = 100;
	rpl::lifetime _strengthLifetime;

};

// A widget variant: paints the blurred backdrop of the content underneath,
// an optional translucent tint on top, and optionally delegates its own
// content drawing (in parent widget coordinates) to a callback painted last.
class PanelBackdropWidget final : public RpWidget {
public:
	using ContentPainter = Fn<void(Painter &p, QRect clip)>;

	PanelBackdropWidget(
		not_null<QWidget*> parent,
		rpl::producer<int> strengths = nullptr);

	void setCapture(Fn<QImage()> capture);
	void setTint(const style::color &tint, int alpha);
	void setContentPainter(ContentPainter painter);
	void invalidate();

protected:
	void paintEvent(QPaintEvent *e) override;

private:
	PanelBackdrop _backdrop;
	std::optional<style::color> _tint;
	int _tintAlpha = 0;
	ContentPainter _contentPainter;

};

} // namespace Ui
