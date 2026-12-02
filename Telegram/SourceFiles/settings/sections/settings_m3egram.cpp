/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "settings/sections/settings_m3egram.h"

#include "base/platform/base_platform_info.h"
#include "core/core_settings.h"
#include "lang/lang_keys.h"
#include "platform/platform_specific.h"
#include "settings/sections/settings_chat.h"
#include "settings/sections/settings_main.h"
#include "settings/sections/settings_plugins.h"
#include "settings/settings_builder.h"
#include "settings/settings_common.h"
#include "ui/effects/panel_backdrop.h"
#include "ui/painter.h"
#include "ui/ui_utility.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/continuous_sliders.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/palette.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"

#include <QtWidgets/QApplication>

namespace Settings {
namespace {

using namespace Builder;

constexpr auto kBlurSliderStep = 25;

class M3eGramSection final : public Section<M3eGramSection> {
public:
	M3eGramSection(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;
};

void PaintBlurSample(QPainter &p, QRect rect) {
	const auto unit = std::max(1, rect.height() / 8);
	auto hq = PainterHighQualityEnabler(p);
	p.fillRect(rect, st::windowBgOver);
	p.setPen(Qt::NoPen);
	p.setBrush(st::activeButtonBg);
	p.drawRoundedRect(
		QRect(rect.width() / 3, unit, rect.width() / 2, unit * 3),
		unit,
		unit);
	p.setBrush(st::windowSubTextFg);
	p.drawRoundedRect(
		QRect(unit * 2, unit * 4, rect.width() / 2, unit * 3),
		unit,
		unit);
}

void AddBlurPreview(
		not_null<Ui::VerticalLayout*> row,
		Core::ChatBlurTarget target,
		rpl::producer<int> strengths) {
	const auto sample = row->add(
		object_ptr<Ui::RpWidget>(row),
		st::settingsBigScalePadding);
	sample->resize(sample->width(), style::ConvertScale(72));
	sample->paintOn([=](QPainter &p) {
		PaintBlurSample(p, sample->rect());
	});
	const auto panel = Ui::CreateChild<Ui::PanelBackdropWidget>(
		sample,
		std::move(strengths));
	const auto composer = (target == Core::ChatBlurTarget::Composer);
	const auto topics = (target == Core::ChatBlurTarget::Topics);
	panel->setTint(
		composer
			? st::historyComposeAreaBg
			: topics
			? st::windowBg
			: st::historyPinnedBg,
		composer ? 130 : 185);
	panel->setCapture([=] {
		const auto area = panel->geometry();
		const auto ratio = style::DevicePixelRatio();
		auto image = QImage(
			area.size() * ratio,
			QImage::Format_ARGB32_Premultiplied);
		if (image.isNull()) {
			return image;
		}
		image.setDevicePixelRatio(ratio);
		auto painter = QPainter(&image);
		painter.translate(-area.topLeft());
		PaintBlurSample(painter, sample->rect());
		painter.end();
		return image;
	});
	panel->setContentPainter([=](Painter &p, QRect) {
		const auto area = panel->geometry();
		const auto inset = style::ConvertScale(8);
		const auto dot = style::ConvertScale(6);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(st::windowFg);
		const auto count = topics ? 3 : 1;
		for (auto i = 0; i != count; ++i) {
			const auto y = area.y() + ((i * 2 + 1) * area.height()) / (count * 2);
			p.drawEllipse(
				QPoint(area.x() + inset + dot / 2, y),
				dot / 2,
				dot / 2);
			p.drawRoundedRect(
				QRect(area.x() + (2 * inset) + dot,
					y - dot / 4,
					std::max(dot, area.width() / 3),
					std::max(1, dot / 2)),
				dot / 4,
				dot / 4);
		}
	});
	sample->sizeValue() | rpl::on_next([=](QSize size) {
		const auto height = size.height() / 2;
		panel->setGeometry(topics
			? QRect(0, 0, size.width() / 3, size.height())
			: QRect(0, composer ? height : 0, size.width(), height));
	}, panel->lifetime());
	panel->show();
}

void AddBlurControl(
		SectionBuilder &builder,
		Core::ChatBlurTarget target,
		QString id,
		const tr::phrase<> *title) {
	builder.addControl({
		.factory = [=](not_null<Ui::VerticalLayout*> container)
				-> object_ptr<Ui::RpWidget> {
			auto row = object_ptr<Ui::VerticalLayout>(container);
			Ui::AddSubsectionTitle(row.data(), (*title)());

			auto control = MakeSliderWithLabel(
				row.data(),
				st::settingsScale,
				st::settingsScaleLabel,
				st::normalFont->spacew * 2,
				st::settingsScaleLabel.style.font->width(u"150%"_q),
				true);
			const auto slider = control.slider;
			const auto label = control.label;
			const auto strengthPreview = row->lifetime().make_state<
				rpl::variable<int>>(Core::ChatBlurStrength(target));
			AddBlurPreview(row.data(), target, strengthPreview->value());
			row->add(std::move(control.widget), st::settingsBigScalePadding);
			slider->setAccessibleName((*title)(tr::now));

			const auto updateLabel = [=](int strength) {
				label->setText(QString::number(strength) + u'%');
				*strengthPreview = strength;
			};
			slider->setPseudoDiscrete(
				Core::kMaxChatBlurStrength / kBlurSliderStep + 1,
				[](int index) { return index * kBlurSliderStep; },
				Core::ChatBlurStrength(target),
				updateLabel,
				[=](int strength) { Core::SetChatBlurStrength(target, strength); });
			Core::ChatBlurStrengthValue(target) | rpl::on_next([=](int strength) {
				updateLabel(strength);
				slider->setValue(strength / float64(Core::kMaxChatBlurStrength));
			}, slider->lifetime());
			return row;
		},
		.id = std::move(id),
		.title = (*title)(),
		.keywords = { u"blur"_q, u"размытие"_q },
	});
}

const auto kMeta = BuildHelper({
	.id = M3eGramSection::Id(),
	.parentId = MainId(),
	.title = &tr::lng_m3e_settings_title,
	.icon = &st::menuIconPalette,
}, [](SectionBuilder &builder) {
	builder.addSkip();
	builder.addSectionButton({
		.title = tr::lng_m3e_plugins_title(),
		.targetSection = PluginsId(),
		.icon = { &st::menuIconManage },
		.keywords = { u"plugins"_q, u"плагины"_q, u"extera"_q },
	});
	builder.addSkip();
	builder.addDivider();
	builder.addSubsectionTitle(tr::lng_m3e_blur_title());
	AddBlurControl(
		builder,
		Core::ChatBlurTarget::Composer,
		u"m3egram/blur-composer"_q,
		&tr::lng_m3e_blur_composer);
	AddBlurControl(
		builder,
		Core::ChatBlurTarget::Pinned,
		u"m3egram/blur-pinned"_q,
		&tr::lng_m3e_blur_pinned);
	AddBlurControl(
		builder,
		Core::ChatBlurTarget::Topics,
		u"m3egram/blur-topics"_q,
		&tr::lng_m3e_blur_topics);
	builder.addSkip();
	if (Platform::IsWindows()) {
		const auto button = builder.addButton({
			.id = u"m3egram/live-background"_q,
			.title = tr::lng_m3e_live_background(),
			.toggled = rpl::single(
				Core::LiveBackgroundEnabled()
			) | rpl::then(Core::liveBackgroundChanges().events() | rpl::map([] {
				return Core::LiveBackgroundEnabled();
			})),
			.keywords = { u"blur"_q, u"размытие"_q, u"фон"_q },
		});
		if (button) {
			button->toggledValue() | rpl::on_next([](bool enabled) {
				if (enabled == Core::LiveBackgroundEnabled()) {
					return;
				}
				Core::SetLiveBackgroundEnabled(enabled);
				for (const auto widget : QApplication::topLevelWidgets()) {
					if (widget->isWindow()) {
						Platform::SetWindowLiveBlur(widget, enabled);
						widget->update();
					}
				}
			}, button->lifetime());
		}
		builder.addSkip();
	}
	builder.addDivider();
	builder.addSubsectionTitle(tr::lng_m3e_accent_title());
	builder.add([](const WidgetContext &ctx) {
		auto row = object_ptr<Ui::VerticalLayout>(ctx.container);
		SetupDefaultThemes(&ctx.controller->window(), row.data());
		return SectionBuilder::WidgetToAdd{ .widget = std::move(row) };
	}, [] {
		return SearchEntry{
			.id = u"m3egram/accent"_q,
			.title = tr::lng_m3e_accent_title(tr::now),
			.keywords = { u"accent"_q, u"color"_q, u"цвет"_q },
		};
	});
	builder.addDividerText(tr::lng_m3e_folder_shortcuts());
	builder.addSkip();
});

M3eGramSection::M3eGramSection(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	build(content, kMeta.build);
	Ui::ResizeFitChild(this, content);
}

rpl::producer<QString> M3eGramSection::title() {
	return tr::lng_m3e_settings_title();
}

} // namespace

Type M3eGramId() {
	return M3eGramSection::Id();
}

} // namespace Settings
