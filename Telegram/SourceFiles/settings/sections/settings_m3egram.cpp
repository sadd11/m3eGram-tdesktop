/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "settings/sections/settings_m3egram.h"

#include "base/platform/base_platform_info.h"
#include "boxes/about_box.h"
#include "core/core_settings.h"
#include "lang/lang_keys.h"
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
#include <QtWidgets/QApplication>

namespace Settings {
namespace {

using namespace Builder;

constexpr auto kBlurSliderStep = 25;

enum class M3ePage {
	Home,
	General,
	Appearance,
	Chats,
	Other,
};

template <M3ePage Page>
class M3eGramSection final : public Section<M3eGramSection<Page>> {
public:
	M3eGramSection(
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
		raw->resize(raw->width(), style::ConvertScale(96));
		const auto version = currentVersionShortText();
		raw->paintOn([=, icon = QIcon(u":/gui/art/m3egram_icon.png"_q)](
				QPainter &p) {
			const auto side = style::ConvertScale(52);
			const auto gap = style::ConvertScale(16);
			const auto top = (raw->height() - side) / 2;
			icon.paint(&p, style::rtlrect(0, top, side, side, raw->width()));

			const auto textLeft = side + gap;
			const auto textWidth = std::max(0, raw->width() - textLeft);
			const auto align = Qt::AlignVCenter
				| (style::RightToLeft() ? Qt::AlignRight : Qt::AlignLeft);
			const auto half = side / 2;
			p.setFont(st::semiboldFont->f);
			p.setPen(st::windowFg);
			p.drawText(
				style::rtlrect(
					textLeft, top, textWidth, half, raw->width()),
				align,
				u"m3eGram"_q);
			p.setFont(st::normalFont->f);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				style::rtlrect(
					textLeft, top + half, textWidth, half, raw->width()),
				align,
				version);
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

const auto kHome = BuildHelper({
	.id = M3eGramSection<M3ePage::Home>::Id(),
	.parentId = MainId(),
	.title = &tr::lng_m3e_settings_title,
	.icon = &st::menuIconPalette,
}, [](SectionBuilder &builder) {
	AddBrandHeader(builder);
	builder.addSubsectionTitle(tr::lng_m3e_categories());
	AddCard(builder, [](auto card, const auto &ctx) {
		AddPageLink(card, ctx, tr::lng_m3e_general(),
			M3eGramSection<M3ePage::General>::Id(), st::menuIconSettings);
		AddPageLink(card, ctx, tr::lng_m3e_appearance(),
			M3eGramSection<M3ePage::Appearance>::Id(), st::menuIconPalette);
		AddPageLink(card, ctx, tr::lng_m3e_chats(),
			M3eGramSection<M3ePage::Chats>::Id(), st::menuIconChatBubble);
		AddPageLink(card, ctx, tr::lng_m3e_plugins_title(),
			PluginsId(), st::menuIconManage);
		AddPageLink(card, ctx, tr::lng_m3e_other(),
			M3eGramSection<M3ePage::Other>::Id(), st::menuIconStar);
	});
	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_m3e_links());
	AddCard(builder, [](auto card, const auto &) {
		AddWebLink(card, tr::lng_m3e_source(),
			QUrl(u"https://github.com/wafuv/m3eGram-tdesktop"_q),
			st::menuIconLink);
	});
	builder.addSkip();
});

const auto kGeneral = BuildHelper({
	.id = M3eGramSection<M3ePage::General>::Id(),
	.parentId = M3eGramId(),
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
	});
	builder.addSkip();
});

const auto kAppearance = BuildHelper({
	.id = M3eGramSection<M3ePage::Appearance>::Id(),
	.parentId = M3eGramId(),
	.title = &tr::lng_m3e_appearance,
	.icon = &st::menuIconPalette,
}, [](SectionBuilder &builder) {
	builder.addSkip();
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
	builder.addSkip();
});

const auto kChats = BuildHelper({
	.id = M3eGramSection<M3ePage::Chats>::Id(),
	.parentId = M3eGramId(),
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
	.id = M3eGramSection<M3ePage::Other>::Id(),
	.parentId = M3eGramId(),
	.title = &tr::lng_m3e_other,
	.icon = &st::menuIconStar,
}, [](SectionBuilder &builder) {
	builder.addSkip();
	AddCard(builder, [](auto card, const auto &) {
		AddWebLink(card, tr::lng_m3e_builds(),
			QUrl(u"https://github.com/wafuv/m3eGram-tdesktop/actions"_q),
			st::menuIconDevices);
		AddWebLink(card, tr::lng_m3e_issues(),
			QUrl(u"https://github.com/wafuv/m3eGram-tdesktop/issues"_q),
			st::menuIconLink);
	});
	builder.addSkip();
});

template <M3ePage Page>
M3eGramSection<Page>::M3eGramSection(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section<M3eGramSection<Page>>(parent, controller) {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	switch (Page) {
	case M3ePage::Home: this->build(content, kHome.build); break;
	case M3ePage::General: this->build(content, kGeneral.build); break;
	case M3ePage::Appearance: this->build(content, kAppearance.build); break;
	case M3ePage::Chats: this->build(content, kChats.build); break;
	case M3ePage::Other: this->build(content, kOther.build); break;
	}
	Ui::ResizeFitChild(this, content);
}

template <M3ePage Page>
rpl::producer<QString> M3eGramSection<Page>::title() {
	switch (Page) {
	case M3ePage::Home: return tr::lng_m3e_settings_title();
	case M3ePage::General: return tr::lng_m3e_general();
	case M3ePage::Appearance: return tr::lng_m3e_appearance();
	case M3ePage::Chats: return tr::lng_m3e_chats();
	case M3ePage::Other: return tr::lng_m3e_other();
	}
	Unexpected("M3EGram settings page.");
}

} // namespace

Type M3eGramId() {
	return M3eGramSection<M3ePage::Home>::Id();
}

} // namespace Settings
