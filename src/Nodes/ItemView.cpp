#include <Nodes/ItemView.h>
#include <Core/Launchpad.h>
#include <CZ/AK/AKTheme.h>
#include <CZ/skia/modules/skparagraph/include/TextStyle.h>
#include <algorithm>
#include <cmath>

using namespace skia::textlayout;

static constexpr size_t MiniColumns { 3 };
static constexpr size_t MiniCount { MiniColumns * MiniColumns };
static constexpr SkScalar LabelGap { 8.f };
static constexpr SkScalar LabelSize { 13.f };

static void Passive(AKNode &node) noexcept
{
    const SkRegion empty;
    node.setInputRegion(&empty);
}

ItemView::ItemView(ItemRef item, AKNode *parent) noexcept : AKContainer(YGFlexDirectionColumn, false, parent),
    item(std::move(item))
{
    if (!this->item->folder)
        appId = this->item->appId;

    init();
}

ItemView::ItemView(const std::string &appId, AKNode *parent) noexcept : AKContainer(YGFlexDirectionColumn, false, parent),
    appId(appId)
{
    init();
}

void ItemView::init() noexcept
{
    Passive(*this);
    Passive(m_tile);
    Passive(m_frame);
    Passive(m_labelBox);
    Passive(m_label);
    layout().setPositionType(YGPositionTypeAbsolute);

    Passive(m_spinner);
    m_spinner.setSpokeColor(CZAdaptiveColor(0xD9FFFFFF));
    GetLaunchpad()->onIconLoaded.subscribe(this, [this](const std::string &id){ iconLoaded(id); });

    for (AKNode *node : std::initializer_list<AKNode*>{ &m_tile, &m_frame, &m_labelBox, &m_spinner })
        node->layout().setPositionType(YGPositionTypeAbsolute);

    m_labelBox.layout().setJustifyContent(YGJustifyCenter);
    m_labelBox.layout().setPosition(YGEdgeLeft, 0.f);

    // White over any picture: a tight dark shadow plus a soft halo
    TextStyle style { m_label.textStyle() };
    SkPaint paint;
    paint.setColor(SK_ColorWHITE);
    paint.setAntiAlias(true);
    style.setColor(SK_ColorWHITE);
    style.setForegroundPaint(paint);
    style.setFontSize(LabelSize);
    style.setFontStyle(SkFontStyle(SkFontStyle::kMedium_Weight, SkFontStyle::kNormal_Width, SkFontStyle::kUpright_Slant));
    style.resetShadows();
    style.addShadow(TextShadow(0x66000000, SkPoint::Make(0.f, 1.f), 1.2));
    style.addShadow(TextShadow(0x59000000, SkPoint::Make(0.f, 0.f), 3.0));
    m_label.setTextStyle(style);
    m_label.setTruncates(true);

    m_frame.setSizeMode(AKImageFrame::SizeMode::Contain);
    refresh();
    apply();
}

void ItemView::refresh() noexcept
{
    Launchpad *launchpad { GetLaunchpad() };

    if (!item || !item->folder)
    {
        const AppInfo *app { launchpad->apps.find(appId) };
        m_label.setText(app ? app->name : appId);
        m_frame.setImageProvider(launchpad->iconProvider(appId));
        m_frame.setVisible(true);
        m_tile.setVisible(m_tileShown);
        m_minis.clear();
        updateSpinner();
        return;
    }

    m_label.setText(item->name);
    m_frame.setVisible(false);
    m_tile.setVisible(true);

    const size_t count { std::min(item->apps.size(), MiniCount) };
    m_minis.resize(count);

    for (size_t i = 0; i < count; i++)
    {
        if (!m_minis[i])
        {
            m_minis[i] = std::make_unique<AKImageFrame>(this);
            Passive(*m_minis[i]);
            m_minis[i]->layout().setPositionType(YGPositionTypeAbsolute);
            m_minis[i]->setSizeMode(AKImageFrame::SizeMode::Contain);
        }

        m_minis[i]->setImageProvider(launchpad->iconProvider(item->apps[i]));
    }

    layoutIcon();
    updateSpinner();
}

void ItemView::iconLoaded(const std::string &id) noexcept
{
    Launchpad *launchpad { GetLaunchpad() };

    // Asked again: now there (or at another size meanwhile, see Launchpad::iconProvider())
    if (!item || !item->folder)
    {
        if (id == appId)
            m_frame.setImageProvider(launchpad->iconProvider(appId));
    }
    else
    {
        for (size_t i = 0; i < m_minis.size() && i < item->apps.size(); i++)
            if (item->apps[i] == id)
                m_minis[i]->setImageProvider(launchpad->iconProvider(id));
    }

    updateSpinner();
}

void ItemView::updateSpinner() noexcept
{
    Launchpad *launchpad { GetLaunchpad() };
    bool loading { false };

    if (!item || !item->folder)
        loading = !launchpad->iconLoaded(appId);
    else
        for (size_t i = 0; !loading && i < m_minis.size() && i < item->apps.size(); i++)
            loading = !launchpad->iconLoaded(item->apps[i]);

    if (loading == m_spinner.visible())
        return;

    m_spinner.setVisible(loading);

    if (loading)
        m_spinner.start();
    else
        m_spinner.stop();
}

void ItemView::setMetrics(SkSize cell, SkScalar icon) noexcept
{
    if (cell == m_cell && icon == m_icon)
        return;

    m_cell = cell;
    m_icon = icon;
    apply();
}

void ItemView::setIconScale(SkScalar scale) noexcept
{
    if (scale == m_scale)
        return;

    m_scale = scale;
    layoutIcon();
}

void ItemView::setTileShown(bool shown) noexcept
{
    if (shown == m_tileShown)
        return;

    m_tileShown = shown;

    if (!item || !item->folder)
        m_tile.setVisible(shown);

    layoutIcon();
}

void ItemView::setViewOpacity(SkScalar opacity) noexcept
{
    m_tile.setOpacity(opacity);
    m_frame.setOpacity(opacity);
    m_spinner.setOpacity(opacity);
    m_label.setOpacity(opacity);

    for (auto &mini : m_minis)
        mini->setOpacity(opacity);
}

SkRect ItemView::iconRect() const noexcept
{
    return SkRect::MakeXYWH(m_pos.x() + (m_cell.width() - m_icon) * 0.5f, m_pos.y(), m_icon, m_icon);
}

void ItemView::setTarget(SkPoint pos, bool jump) noexcept
{
    m_target = pos;

    if (jump && m_pos != pos)
    {
        m_pos = pos;
        applyPos();
    }
}

void ItemView::setOrigin(SkPoint origin) noexcept
{
    if (m_origin == origin)
        return;

    m_origin = origin;
    applyPos();
}

void ItemView::applyPos() noexcept
{
    layout().setPosition(YGEdgeLeft, std::round(m_pos.x() - m_origin.x()));
    layout().setPosition(YGEdgeTop, std::round(m_pos.y() - m_origin.y()));
}

bool ItemView::step(SkScalar k) noexcept
{
    if (m_pos == m_target)
        return false;

    const SkPoint left { m_target - m_pos };

    if (std::abs(left.x()) < 0.5f && std::abs(left.y()) < 0.5f)
        m_pos = m_target;
    else
        m_pos += left * k;

    applyPos();
    return true;
}

void ItemView::apply() noexcept
{
    layout().setWidth(m_cell.width());
    layout().setHeight(m_cell.height());
    m_labelBox.layout().setPosition(YGEdgeTop, std::round(m_icon + LabelGap));
    m_labelBox.layout().setWidth(m_cell.width());
    m_label.layout().setMaxWidth(m_cell.width() - 6.f);
    layoutIcon();
}

void ItemView::layoutIcon() noexcept
{
    // Whole units: the icons stay on the pixel grid
    const SkScalar size { std::round(m_icon * m_scale) };
    const SkScalar left { std::round((m_cell.width() - size) * 0.5f) };
    const SkScalar top { std::round((m_icon - size) * 0.5f) };
    const bool folder { item && item->folder };

    // The tile behind an app is a bit bigger than its icon
    const SkScalar grow { !folder && m_tileShown ? std::round(size * 0.12f) : 0.f };
    m_tile.layout().setPosition(YGEdgeLeft, left - grow);
    m_tile.layout().setPosition(YGEdgeTop, top - grow);
    m_tile.layout().setWidth(size + 2 * grow);
    m_tile.layout().setHeight(size + 2 * grow);
    m_tile.setBorderRadius(CZBorderRadius::Make(Int32(std::round((size + 2 * grow) * 0.24f))));

    m_frame.layout().setPosition(YGEdgeLeft, left);
    m_frame.layout().setPosition(YGEdgeTop, top);
    m_frame.layout().setWidth(size);
    m_frame.layout().setHeight(size);

    const SkScalar spinner { std::round(std::clamp(size * 0.3f, 12.f, 32.f)) };
    m_spinner.setSize(Int32(spinner));
    m_spinner.layout().setPosition(YGEdgeLeft, left + std::round((size - spinner) * 0.5f));
    m_spinner.layout().setPosition(YGEdgeTop, top + std::round((size - spinner) * 0.5f));

    if (m_minis.empty())
        return;

    // The group's apps: a grid inside the tile
    const SkScalar pad { std::round(size * 0.13f) };
    const SkScalar gap { std::round(size * 0.055f) };
    const SkScalar mini { std::floor((size - 2 * pad - (MiniColumns - 1) * gap) / MiniColumns) };

    for (size_t i = 0; i < m_minis.size(); i++)
    {
        AKLayout &l { m_minis[i]->layout() };
        l.setPosition(YGEdgeLeft, left + pad + SkScalar(i % MiniColumns) * (mini + gap));
        l.setPosition(YGEdgeTop, top + pad + SkScalar(i / MiniColumns) * (mini + gap));
        l.setWidth(mini);
        l.setHeight(mini);
    }
}
