/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "settings/sections/settings_wafgram.h"

#include "base/platform/base_platform_info.h"
#include "boxes/about_box.h"
#include "boxes/background_box.h"
#include "core/core_settings.h"
#include "data/data_wall_paper.h"
#include "lang/lang_keys.h"
#include "mainwidget.h"
#include "platform/platform_specific.h"
#include "settings/sections/settings_advanced.h"
#include "settings/sections/settings_chat.h"
#include "settings/sections/settings_folders.h"
#include "settings/sections/settings_local_storage.h"
#include "settings/sections/settings_main.h"
#include "settings/sections/settings_notifications.h"
#include "settings/sections/settings_plugins.h"
#include "settings/sections/settings_privacy_security.h"
#include "settings/sections/settings_shortcuts.h"
#include "settings/settings_builder.h"
#include "settings/settings_common.h"
#include "settings/settings_common_session.h"
#include "ui/chat/message_bubble.h"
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

#include <QtGui/QDesktopServices>
#include <QtGui/QIcon>
#include <QtGui/QPainterPath>

namespace Settings {
namespace {

using namespace Builder;

constexpr auto kBlurSliderStep = 25;

enum class WafGramPage {
	Home,
	General,
	Appearance,
	MessageStyles,
	Chats,
	Other,
};

template <WafGramPage Page>
class WafGramSection final : public Section<WafGramSection<Page>> {
public:
	WafGramSection(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;
};

void SetupCard(not_null<Ui::RpWidget*> card) {
	card->paintOn([=](QPainter &p) {
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(st::windowBgOver);
		p.drawRoundedRect(
			card->rect(),
			st::settingsM3eCardRadius,
			st::settingsM3eCardRadius);
	});
}

void AddCard(
		SectionBuilder &builder,
		Fn<void(not_null<Ui::VerticalLayout*>, const WidgetContext&)> fill) {
	builder.add([fill = std::move(fill)](const WidgetContext &ctx) {
		auto card = object_ptr<Ui::VerticalLayout>(ctx.container);
		SetupCard(card.data());
		fill(card.data(), ctx);
		return SectionBuilder::WidgetToAdd{
			.widget = std::move(card),
			.margin = st::settingsM3eCardMargin,
		};
	});
}

void AddPageLink(
		not_null<Ui::VerticalLayout*> card,
		const WidgetContext &ctx,
		rpl::producer<QString> title,
		Type section,
		const style::icon &icon) {
	AddButtonWithIcon(
		card,
		std::move(title),
		st::settingsM3eCardButton,
		{ &icon }
	)->setClickedCallback([showOther = ctx.showOther, section] {
		showOther(section);
	});
}

void AddWebLink(
		not_null<Ui::VerticalLayout*> card,
		rpl::producer<QString> title,
		QUrl url,
		const style::icon &icon) {
	AddButtonWithIcon(
		card,
		std::move(title),
		st::settingsM3eCardButton,
		{ &icon }
	)->setClickedCallback([url = std::move(url)] {
		QDesktopServices::openUrl(url);
	});
}

void AddBrandHeader(SectionBuilder &builder) {
	builder.add([](const WidgetContext &ctx) {
		auto header = object_ptr<Ui::RpWidget>(ctx.container);
		const auto raw = header.data();
		raw->resize(raw->width(), st::settingsM3eHeaderHeight);
		const auto version = currentVersionShortText();
		raw->paintOn([=, icon = QIcon(u":/gui/art/wafgram_icon.png"_q)](
				QPainter &p) {
			auto hq = PainterHighQualityEnabler(p);
			p.setPen(Qt::NoPen);
			p.setBrush(st::dialogsBgActive);
			p.drawRoundedRect(
				raw->rect(),
				st::settingsM3eHeaderRadius,
				st::settingsM3eHeaderRadius);
			const auto side = st::settingsM3eHeaderIconSize;
			const auto padding = st::settingsM3eHeaderPadding;
			const auto gap = st::settingsM3eHeaderGap;
			const auto top = (raw->height() - side) / 2;
			icon.paint(&p, style::rtlrect(
				padding, top, side, side, raw->width()));

			const auto textLeft = padding + side + gap;
			const auto textWidth = std::max(0, raw->width() - textLeft - padding);
			const auto align = Qt::AlignVCenter
				| (style::RightToLeft() ? Qt::AlignRight : Qt::AlignLeft);
			const auto titleHeight = st::settingsM3eHeaderTitleHeight;
			p.setFont(st::settingsM3eHeaderTitleFont->f);
			p.setPen(st::dialogsNameFgActive);
			p.drawText(
				style::rtlrect(
					textLeft, top, textWidth, titleHeight, raw->width()),
				align,
				st::settingsM3eHeaderTitleFont->elided(u"WafGram"_q, textWidth));
			p.setFont(st::normalFont->f);
			p.setPen(st::dialogsTextFgActive);
			p.drawText(
				style::rtlrect(
					textLeft,
					top + titleHeight,
					textWidth,
					side - titleHeight,
					raw->width()),
				align,
				st::normalFont->elided(version, textWidth));
		});
		return SectionBuilder::WidgetToAdd{
			.widget = std::move(header),
			.margin = st::settingsM3eHeaderMargin,
		};
	});
}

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
			SetupCard(row.data());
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
		.margin = st::settingsM3eCardMargin,
		.keywords = { u"blur"_q, u"размытие"_q },
	});
}

void UpdateGlassSetting(
		const Core::MessageGlassSettings &value,
		bool Core::MessageGlassSettings::*field,
		bool checked) {
	auto result = value;
	result.*field = checked;
	if (field == &Core::MessageGlassSettings::enabled
		&& checked
		&& result.style == Core::MessageBubbleStyle::Standard) {
		result.style = Core::MessageBubbleStyle::Liquid;
	}
	Core::SetMessageGlass(result);
}

void AddGlassToggle(
		not_null<Ui::VerticalLayout*> layout,
		rpl::producer<QString> title,
		bool Core::MessageGlassSettings::*field) {
	const auto button = AddButtonWithIcon(
		layout, std::move(title), st::settingsWafCardToggle)->toggleOn(
		Core::MessageGlassValue() | rpl::map([=](const auto &value) {
			return value.*field;
		}) | rpl::distinct_until_changed());
	button->toggledValue() | rpl::on_next([=](bool checked) {
		UpdateGlassSetting(Core::MessageGlass(), field, checked);
	}, button->lifetime());
}

void AddGlassSlider(
		not_null<Ui::VerticalLayout*> layout,
		not_null<rpl::variable<Core::MessageGlassSettings>*> preview,
		const tr::phrase<> &title,
		int Core::MessageGlassSettings::*field,
		int max) {
	Ui::AddSubsectionTitle(layout, title());
	auto row = MakeSliderWithLabel(
		layout,
		st::settingsScale,
		st::settingsScaleLabel,
		st::normalFont->spacew * 2,
		st::settingsScaleLabel.style.font->width(u"150%"_q),
		true);
	const auto slider = row.slider;
	const auto label = row.label;
	slider->setAccessibleName(title(tr::now));
	layout->add(std::move(row.widget), st::settingsBigScalePadding);
	const auto setLabel = [=](int value) {
		label->setText((field == &Core::MessageGlassSettings::outgoingTint && !value)
			? tr::lng_m3e_glass_auto(tr::now)
			: (QString::number(value) + u'%'));
	};
	slider->setPseudoDiscrete(
		max + 1,
		[](int index) { return index; },
		Core::MessageGlass().*field,
		[=](int value) {
			auto current = preview->current();
			current.*field = value;
			*preview = current;
			setLabel(value);
		},
		[=](int value) {
			auto current = Core::MessageGlass();
			current.*field = value;
			Core::SetMessageGlass(current);
		});
	Core::MessageGlassValue() | rpl::map([=](const auto &value) {
		return value.*field;
	}) | rpl::distinct_until_changed() | rpl::on_next([=](int value) {
		setLabel(value);
		slider->setValue(value / float64(max));
	}, slider->lifetime());
}

QImage GlassPreviewWallpaper() {
	auto image = QImage(240, 96, QImage::Format_RGB32);
	auto diagonal = QLinearGradient(0, 0, image.width(), image.height());
	diagonal.setColorAt(0., QColor(38, 92, 116));
	diagonal.setColorAt(0.48, QColor(99, 131, 119));
	diagonal.setColorAt(1., QColor(130, 88, 138));
	auto p = QPainter(&image);
	p.fillRect(image.rect(), diagonal);
	p.setPen(Qt::NoPen);
	p.setRenderHint(QPainter::Antialiasing);
	p.setBrush(QColor(248, 222, 166, 166));
	p.drawEllipse(QRect(19, -12, 80, 79));
	p.setBrush(QColor(31, 52, 96, 190));
	p.drawEllipse(QRect(84, 31, 102, 85));
	p.setBrush(QColor(214, 151, 180, 147));
	p.drawEllipse(QRect(151, -13, 63, 63));
	p.end();
	return image;
}

void AddGlassPreview(
		not_null<Ui::VerticalLayout*> layout,
		rpl::producer<Core::MessageGlassSettings> values) {
	auto widget = object_ptr<Ui::RpWidget>(layout);
	const auto raw = widget.data();
	raw->resize(raw->width(), style::ConvertScale(132));
	const auto wallpaper = raw->lifetime().make_state<QImage>(GlassPreviewWallpaper());
	const auto softened = raw->lifetime().make_state<QImage>();
	const auto settings = raw->lifetime().make_state<Core::MessageGlassSettings>();
	const auto incoming = tr::lng_m3e_glass_sample_in(tr::now);
	const auto outgoing = tr::lng_m3e_glass_sample_out(tr::now);
	std::move(values) | rpl::on_next([=](const auto &value) {
		if (softened->isNull()
			|| value.blur != settings->blur
			|| value.saturation != settings->saturation) {
			*softened = Ui::PrepareGlassWallpaper(
				*wallpaper, value.blur, value.saturation);
		}
		*settings = value;
		raw->update();
	}, raw->lifetime());
	raw->paintOn([=](QPainter &p) {
		auto hq = PainterHighQualityEnabler(p);
		const auto viewport = raw->rect();
		auto clip = QPainterPath();
		clip.addRoundedRect(QRectF(viewport), st::settingsM3eCardRadius,
			st::settingsM3eCardRadius);
		p.setClipPath(clip, Qt::IntersectClip);
		p.drawImage(viewport, *wallpaper);

		const auto inset = style::ConvertScale(14);
		const auto height = style::ConvertScale(34);
		const auto width = std::min(
			style::ConvertScale(230), std::max(0, viewport.width() - 2 * inset));
		auto rounding = Ui::BubbleRounding();
		rounding.topLeft = rounding.topRight
			= rounding.bottomLeft = rounding.bottomRight
			= Ui::BubbleCornerRounding::Large;
		const auto bubble = [&](bool out) {
			const auto area = QRect(
				out ? viewport.width() - inset - width : inset,
				out ? viewport.height() - height - inset : inset,
				width,
				height);
			const auto tint = (out ? st::msgOutBg : st::msgInBg)->c;
			const auto text = (out ? st::historyTextOutFg : st::historyTextInFg)->c;
			if (settings->enabled && (out ? settings->outgoing : settings->incoming)) {
				const auto glass = Ui::GlassBubble{
					.geometry = area,
					.rounding = rounding,
					.wallpaper = *softened,
					.viewport = viewport,
					.tint = tint,
					.text = text,
					.opacity = (out && settings->outgoingTint)
						? settings->outgoingTint
						: settings->tint,
					.highlight = settings->highlight,
					.outline = settings->outline,
					.rimWallpaper = wallpaper,
				};
				Ui::PaintGlassBubble(p, glass);
			} else {
				p.setPen(Qt::NoPen);
				p.setBrush(tint);
				p.drawRoundedRect(area, height / 2, height / 2);
			}
			p.setFont(st::normalFont->f);
			p.setPen(text);
			const auto textArea = area.marginsRemoved({ inset, 0, inset, 0 });
			p.drawText(textArea, Qt::AlignVCenter | Qt::AlignLeft,
				st::normalFont->elided(out ? outgoing : incoming, textArea.width()));
		};
		bubble(false);
		bubble(true);
	});
	layout->add(std::move(widget), st::settingsM3eCardMargin);
}

void AddGlassPreset(
		not_null<Ui::VerticalLayout*> layout,
		Core::MessageBubbleStyle style,
		rpl::producer<QString> title) {
	AddButtonWithLabel(
		layout,
		std::move(title),
		Core::MessageGlassValue() | rpl::map([=](const auto &value) {
			const auto active = value.enabled
				? value.style : Core::MessageBubbleStyle::Standard;
			return (active == style) ? u"\u2713"_q : QString();
		}),
		st::settingsWafCardToggle
	)->setClickedCallback([=] {
		const auto current = Core::MessageGlass();
		auto preset = Core::MessageGlassPreset(style);
		preset.incoming = current.incoming;
		preset.outgoing = current.outgoing;
		Core::SetMessageGlass(preset);
	});
}

void SetupMessageStyles(not_null<Ui::VerticalLayout*> layout) {
	using namespace Core;
	const auto preview = layout->lifetime().make_state<
		rpl::variable<MessageGlassSettings>>(MessageGlass());
	MessageGlassValue() | rpl::on_next([=](const auto &value) {
		*preview = value;
	}, layout->lifetime());
	Ui::AddSkip(layout);
	AddGlassPreview(layout, preview->value());
	Ui::AddSkip(layout);
	const auto toggles = layout->add(
		object_ptr<Ui::VerticalLayout>(layout), st::settingsM3eCardMargin);
	SetupCard(toggles);
	AddGlassToggle(toggles, tr::lng_m3e_glass_enable(), &MessageGlassSettings::enabled);
	AddGlassToggle(toggles, tr::lng_m3e_glass_in(), &MessageGlassSettings::incoming);
	AddGlassToggle(toggles, tr::lng_m3e_glass_out(), &MessageGlassSettings::outgoing);
	AddGlassToggle(toggles, tr::lng_m3e_glass_outline(), &MessageGlassSettings::outline);
	Ui::AddSkip(layout);
	Ui::AddSubsectionTitle(layout, tr::lng_m3e_glass_presets());
	const auto presets = layout->add(
		object_ptr<Ui::VerticalLayout>(layout), st::settingsM3eCardMargin);
	SetupCard(presets);
	AddGlassPreset(presets, MessageBubbleStyle::Liquid, tr::lng_m3e_glass_liquid());
	AddGlassPreset(presets, MessageBubbleStyle::Clear, tr::lng_m3e_glass_clear());
	AddGlassPreset(presets, MessageBubbleStyle::Frosted, tr::lng_m3e_glass_frosted());
	AddGlassPreset(presets, MessageBubbleStyle::Haze, tr::lng_m3e_glass_haze());
	AddGlassPreset(presets, MessageBubbleStyle::Classic, tr::lng_m3e_glass_classic());
	AddGlassPreset(presets, MessageBubbleStyle::Standard, tr::lng_m3e_glass_standard());
	Ui::AddSkip(layout);
	const auto controls = layout->add(
		object_ptr<Ui::VerticalLayout>(layout), st::settingsM3eCardMargin);
	SetupCard(controls);
	AddGlassSlider(controls, preview, tr::lng_m3e_glass_tint,
		&MessageGlassSettings::tint, 100);
	AddGlassSlider(controls, preview, tr::lng_m3e_glass_out_tint,
		&MessageGlassSettings::outgoingTint, 100);
	AddGlassSlider(controls, preview, tr::lng_m3e_glass_blur,
		&MessageGlassSettings::blur, 100);
	AddGlassSlider(controls, preview, tr::lng_m3e_glass_saturation,
		&MessageGlassSettings::saturation, 150);
	AddGlassSlider(controls, preview, tr::lng_m3e_glass_highlight,
		&MessageGlassSettings::highlight, 100);
	Ui::AddSkip(layout);
	AddButtonWithIcon(
		layout,
		tr::lng_m3e_glass_reset(),
		st::settingsButton,
		{ &st::menuIconRestore }
	)->setClickedCallback([] {
		SetMessageGlass(MessageGlassPreset(MessageBubbleStyle::Standard));
	});
	Ui::AddSkip(layout);
}

const auto kHome = BuildHelper({
	.id = WafGramSection<WafGramPage::Home>::Id(),
	.parentId = MainId(),
	.title = &tr::lng_m3e_settings_title,
	.icon = &st::menuIconPalette,
}, [](SectionBuilder &builder) {
	AddBrandHeader(builder);
	builder.addSubsectionTitle(tr::lng_m3e_categories());
	AddCard(builder, [](auto card, const auto &ctx) {
		AddPageLink(card, ctx, tr::lng_m3e_general(),
			WafGramSection<WafGramPage::General>::Id(), st::menuIconSettings);
		AddPageLink(card, ctx, tr::lng_m3e_appearance(),
			WafGramSection<WafGramPage::Appearance>::Id(), st::menuIconPalette);
		AddPageLink(card, ctx, tr::lng_m3e_chats(),
			WafGramSection<WafGramPage::Chats>::Id(), st::menuIconChatBubble);
		AddPageLink(card, ctx, tr::lng_m3e_plugins_title(),
			PluginsId(), st::menuIconManage);
		AddPageLink(card, ctx, tr::lng_m3e_other(),
			WafGramSection<WafGramPage::Other>::Id(), st::menuIconStar);
	});
	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_m3e_links());
	AddCard(builder, [](auto card, const auto &) {
		AddWebLink(card, tr::lng_m3e_source(),
			QUrl(u"https://github.com/wafuv/WafGram"_q),
			st::menuIconLink);
	});
	builder.addSkip();
});

const auto kGeneral = BuildHelper({
	.id = WafGramSection<WafGramPage::General>::Id(),
	.parentId = WafGramId(),
	.title = &tr::lng_m3e_general,
	.icon = &st::menuIconSettings,
}, [](SectionBuilder &builder) {
	builder.addSkip();
	AddCard(builder, [](auto card, const auto &ctx) {
		AddPageLink(card, ctx, tr::lng_settings_section_notify(),
			NotificationsId(), st::menuIconNotifications);
		AddPageLink(card, ctx, tr::lng_m3e_storage(),
			LocalStorageId(), st::menuIconStorage);
		AddPageLink(card, ctx, tr::lng_m3e_privacy(),
			PrivacySecurityId(), st::menuIconLock);
		AddPageLink(card, ctx, tr::lng_settings_advanced(),
			AdvancedId(), st::menuIconSettings);
		SetupLanguageButton(&ctx.controller->window(), card);
	});
	builder.addSkip();
});

const auto kAppearance = BuildHelper({
	.id = WafGramSection<WafGramPage::Appearance>::Id(),
	.parentId = WafGramId(),
	.title = &tr::lng_m3e_appearance,
	.icon = &st::menuIconPalette,
}, [](SectionBuilder &builder) {
	builder.addSkip();
	AddCard(builder, [](auto card, const auto &ctx) {
		AddPageLink(card, ctx, tr::lng_m3e_message_styles(),
			WafGramSection<WafGramPage::MessageStyles>::Id(), st::menuIconChatBubble);
	});
	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_m3e_wallpaper_title());
	AddCard(builder, [](auto card, const auto &ctx) {
		const auto controller = ctx.controller;
		AddButtonWithIcon(
			card,
			tr::lng_backgrounds_header(),
			st::settingsM3eCardButton,
			{ &st::menuIconPhoto }
		)->setClickedCallback([=] {
			controller->show(Box<BackgroundBox>(controller));
		});
		AddButtonWithIcon(
			card,
			tr::lng_m3e_wallpaper_reset(),
			st::settingsM3eCardButton,
			{ &st::menuIconRestore }
		)->setClickedCallback([=] {
			controller->content()->setChatBackground(Data::DefaultWallPaper());
		});
	});
	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_m3e_blur_title());
	AddBlurControl(
		builder,
		Core::ChatBlurTarget::Composer,
		u"wafgram/blur-composer"_q,
		&tr::lng_m3e_blur_composer);
	AddBlurControl(
		builder,
		Core::ChatBlurTarget::Pinned,
		u"wafgram/blur-pinned"_q,
		&tr::lng_m3e_blur_pinned);
	AddBlurControl(
		builder,
		Core::ChatBlurTarget::Topics,
		u"wafgram/blur-topics"_q,
		&tr::lng_m3e_blur_topics);
	builder.addSkip();
	if (Platform::IsWindows()) {
		const auto button = builder.addButton({
			.id = u"wafgram/live-background"_q,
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
			.id = u"wafgram/accent"_q,
			.title = tr::lng_m3e_accent_title(tr::now),
			.keywords = { u"accent"_q, u"color"_q, u"цвет"_q },
		};
	});
	builder.addSkip();
});

const auto kMessageStyles = BuildHelper({
	.id = WafGramSection<WafGramPage::MessageStyles>::Id(),
	.parentId = WafGramSection<WafGramPage::Appearance>::Id(),
	.title = &tr::lng_m3e_message_styles,
	.icon = &st::menuIconChatBubble,
}, [](SectionBuilder &builder) {
	builder.add([](const WidgetContext &ctx) {
		auto row = object_ptr<Ui::VerticalLayout>(ctx.container);
		SetupMessageStyles(row.data());
		return SectionBuilder::WidgetToAdd{ .widget = std::move(row) };
	}, [] {
		return SearchEntry{
			.id = u"wafgram/message-glass"_q,
			.title = tr::lng_m3e_glass_enable(tr::now),
			.keywords = { u"glass"_q, u"стекло"_q, u"пузыри"_q },
		};
	});
});

const auto kChats = BuildHelper({
	.id = WafGramSection<WafGramPage::Chats>::Id(),
	.parentId = WafGramId(),
	.title = &tr::lng_m3e_chats,
	.icon = &st::menuIconChatBubble,
}, [](SectionBuilder &builder) {
	builder.addSkip();
	AddCard(builder, [](auto card, const auto &ctx) {
		AddPageLink(card, ctx, tr::lng_m3e_chat_folders(),
			FoldersId(), st::menuIconAddToFolder);
		AddPageLink(card, ctx, tr::lng_settings_shortcuts(),
			ShortcutsId(), st::menuIconShortcut);
		AddPageLink(card, ctx, tr::lng_m3e_chat_options(),
			ChatId(), st::menuIconChatBubble);
	});
	builder.addDividerText(tr::lng_m3e_folder_shortcuts());
	builder.addSkip();
});

const auto kOther = BuildHelper({
	.id = WafGramSection<WafGramPage::Other>::Id(),
	.parentId = WafGramId(),
	.title = &tr::lng_m3e_other,
	.icon = &st::menuIconStar,
}, [](SectionBuilder &builder) {
	builder.addSkip();
	AddCard(builder, [](auto card, const auto &) {
		AddWebLink(card, tr::lng_m3e_builds(),
			QUrl(u"https://github.com/wafuv/WafGram/actions"_q),
			st::menuIconDevices);
		AddWebLink(card, tr::lng_m3e_issues(),
			QUrl(u"https://github.com/wafuv/WafGram/issues"_q),
			st::menuIconLink);
	});
	builder.addSkip();
});

template <WafGramPage Page>
WafGramSection<Page>::WafGramSection(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section<WafGramSection<Page>>(parent, controller) {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	switch (Page) {
	case WafGramPage::Home: this->build(content, kHome.build); break;
	case WafGramPage::General: this->build(content, kGeneral.build); break;
	case WafGramPage::Appearance: this->build(content, kAppearance.build); break;
	case WafGramPage::MessageStyles: this->build(content, kMessageStyles.build); break;
	case WafGramPage::Chats: this->build(content, kChats.build); break;
	case WafGramPage::Other: this->build(content, kOther.build); break;
	}
	Ui::ResizeFitChild(this, content);
}

template <WafGramPage Page>
rpl::producer<QString> WafGramSection<Page>::title() {
	switch (Page) {
	case WafGramPage::Home: return tr::lng_m3e_settings_title();
	case WafGramPage::General: return tr::lng_m3e_general();
	case WafGramPage::Appearance: return tr::lng_m3e_appearance();
	case WafGramPage::MessageStyles: return tr::lng_m3e_message_styles();
	case WafGramPage::Chats: return tr::lng_m3e_chats();
	case WafGramPage::Other: return tr::lng_m3e_other();
	}
	Unexpected("WafGram settings page.");
}

} // namespace

Type WafGramId() {
	return WafGramSection<WafGramPage::Home>::Id();
}

} // namespace Settings
