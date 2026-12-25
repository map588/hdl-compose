// GUI scene item classes placed in the canvas QGraphicsScene.
//
// All graphics-item class declarations live here under namespace hdlc.
// Method bodies that depend on WireTool, CanvasLayer, or app-level dialog
// helpers are declared here and defined out-of-line in app.cpp (wrapped in
// `namespace hdlc { ... }`) until canvas.h/.cpp is extracted.

#pragma once

#include "canvas_constants.h"

#include <QColor>
#include <QFont>
#include <QGraphicsEllipseItem>
#include <QGraphicsItem>
#include <QGraphicsPathItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsSceneContextMenuEvent>
#include <QGraphicsSceneHoverEvent>
#include <QGraphicsSceneMouseEvent>
#include <QHash>
#include <QImage>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QPen>
#include <QPointF>
#include <QPolygonF>
#include <QSet>
#include <QString>
#include <QStringLiteral>
#include <QStyle>
#include <QStyleOptionGraphicsItem>
#include <QTimer>
#include <QVector>
#include <cmath>
#include <memory>
#include <vector>

#include "hdl-compose/src/gui/bridge.cxxqt.h"

namespace hdlc {

// The symbol of a built-in gate (module name "$and", "$nor_vec", ...): the
// image of its operation from the folder "logic_gates", in the color of
// the text of a block. A vector gate has the symbol of its scalar gate. A
// null image for a module that is not a gate.
QImage gate_symbol(const QString &module);
// The color of that symbol.
inline const QColor kGateSymbolColor(232, 234, 238);

class WireTool;
class CanvasLayer;

enum class PinSide { Left, Right };

class InstanceItem;
class TopPortItem;
class PortPinItem;

// Width annotation rendered next to multi-bit pins ("[N-1:0]").
inline QString format_width(int w) {
    if (w <= 0)
        return QString();
    return QStringLiteral("[%1:0]").arg(w - 1);
}

// Find the index of an instance by name in the bridge's instance list.
// Definition lives in app.cpp inside `namespace hdlc { ... }`.
int find_instance_index(AppState *state, const QString &name);

// --- NetKey ------------------------------------------------------------------
//
// Codec for the string keys the canvas exchanges with the bridge:
//   "<inst>.<port>"   instance pin
//   "top:<name>"      top-level port
//   either form may carry a "[h]" / "[h:l]" slice suffix
// All construction and parsing of these strings lives here.
struct NetKey {
    QString instance; // empty for top-level ports
    QString port;     // port (or top-port) name, slice suffix stripped
    bool is_top = false;
    bool valid = false;

    static QString topPrefix() { return QStringLiteral("top:"); }
    static QString forTop(const QString &name) { return topPrefix() + name; }
    static QString forPin(const QString &inst, const QString &port) {
        return QStringLiteral("%1.%2").arg(inst, port);
    }
    // Strip a trailing "[...]" slice suffix.
    static QString base(const QString &key) {
        int b = key.indexOf(QChar('['));
        return (b >= 0) ? key.left(b) : key;
    }
    static NetKey parse(const QString &key) {
        NetKey k;
        QString s = base(key);
        if (s.startsWith(topPrefix())) {
            k.is_top = true;
            k.port = s.mid(4);
            k.valid = !k.port.isEmpty();
            return k;
        }
        int dot = s.indexOf(QChar('.'));
        if (dot <= 0 || dot == s.size() - 1)
            return k;
        k.instance = s.left(dot);
        k.port = s.mid(dot + 1);
        k.valid = true;
        return k;
    }
};

// --- JunctionDotItem --------------------------------------------------------

class JunctionDotItem : public QGraphicsEllipseItem {
  public:
    // `net_key` is the net of the route that has this dot (WireItem::netKey).
    JunctionDotItem(const QPointF &center, const QColor &color, const QString &net_key)
        : QGraphicsEllipseItem(center.x() - kJunctionDotRadius, center.y() - kJunctionDotRadius,
                               2 * kJunctionDotRadius, 2 * kJunctionDotRadius),
          m_net_key(net_key) {
        setBrush(color);
        QPen pen(color);
        pen.setCosmetic(true);
        setPen(pen);
        setZValue(2);
    }

    const QString &netKey() const { return m_net_key; }

  private:
    QString m_net_key;
};

// --- WireItem ---------------------------------------------------------------

// Wiring-mode accent: armed-pin halo + provisional wire. Deliberately cyan —
// nothing else on the canvas uses it, so "wiring in progress" can't be
// mistaken for the amber/red validation rings or the blue selection disc.
inline const QColor kWiringAccent(0, 210, 255);

class WireItem : public QGraphicsPathItem {
  public:
    // `net_key` is the identity of the net (AppState::wire_net). The source
    // key is only the pin that the port_map entry references; it is not
    // always the driver, so it does not identify the net.
    WireItem(const QString &source_key, const QString &target_key, const QString &net_key)
        : m_source_key(source_key), m_target_key(target_key), m_net_key(net_key) {
        // The name of the wire for a tool that reads the scene, for example
        // a test of the application. The user does not see it.
        setData(Qt::AccessibleTextRole, QStringLiteral("%1 -> %2").arg(source_key, target_key));
        setFlag(QGraphicsItem::ItemIsSelectable, true);
        setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
        setAcceptHoverEvents(true);
        QPen pen(colorForNet(net_key), 1.5);
        pen.setCosmetic(true);
        setPen(pen);
    }

    static QColor colorForNet(const QString &key) {
        // FNV-1a instead of qHash: qHash is seeded per-process, which made
        // net colors change on every app launch.
        quint32 h = 2166136261u;
        for (QChar c : key) {
            h ^= c.unicode();
            h *= 16777619u;
        }
        int hue = static_cast<int>(h % 360);
        return QColor::fromHsv(hue, 110, 200);
    }

    const QString &sourceKey() const { return m_source_key; }
    const QString &targetKey() const { return m_target_key; }
    const QString &netKey() const { return m_net_key; }

    void setWaypoints(const QVector<QPointF> &pts) {
        m_waypoints = pts;
        QPainterPath p;
        if (!pts.isEmpty()) {
            p.moveTo(pts.first());
            for (int i = 1; i < pts.size(); ++i)
                p.lineTo(pts[i]);
        }
        setPath(p);
    }

    const QVector<QPointF> &waypoints() const { return m_waypoints; }

    QPainterPath shape() const override {
        QPainterPathStroker stroker;
        stroker.setWidth(10.0);
        // The whole run is hoverable/clickable — including the port stubs, so
        // net-hover lights up right to the pin — except a small disc at each
        // endpoint, which is cleared so clicks there always reach the pin
        // underneath instead of the wire.
        QPainterPath s = stroker.createStroke(path());
        if (m_waypoints.size() >= 2) {
            QPainterPath ends;
            constexpr qreal r = 14.0;
            ends.addEllipse(m_waypoints.first(), r, r);
            ends.addEllipse(m_waypoints.last(), r, r);
            s = s.subtracted(ends);
        }
        return s;
    }

    QRectF boundingRect() const override {
        return QGraphicsPathItem::boundingRect().adjusted(-16, -16, 16, 16);
    }

    void setAppState(AppState *s) { m_state = s; }
    void setWidth(int w) {
        m_width = w;
        refreshPen();
    }
    void setCanvasLayer(CanvasLayer *layer) { m_layer = layer; }

  protected:
    // Armed wiring click on a wire joins the armed pin to this wire's net;
    // otherwise the click selects the wire as before. Body in canvas.cpp
    // (needs the full CanvasLayer type).
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override;

  public:
    // Net highlight: brighter, thicker pen on every wire of the net under
    // the pointer so fan-out is traceable. Driven by
    // CanvasLayer::setHoveredNet.
    void setNetHover(bool hover) {
        if (m_net_hover == hover)
            return;
        m_net_hover = hover;
        refreshPen();
    }

    // While a different net has the highlight, this wire fades so that net
    // can be followed through a dense area. Driven by
    // CanvasLayer::setHoveredNet.
    void setNetDimmed(bool dimmed) {
        if (m_net_dimmed == dimmed)
            return;
        m_net_dimmed = dimmed;
        refreshPen();
    }

    // Base weight scales with bus width so buses read heavier than scalars.
    void refreshPen() {
        QColor c = colorForNet(m_net_key);
        qreal base = m_width > 1 ? 2.2 : 1.5;
        if (m_net_hover) {
            c = QColor::fromHsv(c.hue(), 160, 255);
            base += 1.0;
        } else if (m_net_dimmed) {
            c.setAlpha(55);
        }
        QPen p(c, base);
        p.setCosmetic(true);
        setPen(p);
    }

    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override {
        if (option->state & QStyle::State_Selected) {
            QPen sel_pen(QColor(66, 180, 244), 2.0);
            sel_pen.setCosmetic(true);
            painter->setPen(sel_pen);
            painter->drawPath(path());
        } else {
            QGraphicsPathItem::paint(painter, option, widget);
        }

        if (m_width <= 1)
            return;
        const QPainterPath p = path();
        if (p.elementCount() < 2)
            return;
        // Prefer the driver stub (first segment) for the width marker: each
        // pin has its own Y, so markers can't stack the way they did on the
        // longest segment — usually a gutter lane 12 px from its neighbours.
        qreal best_len = 0;
        QPointF a, b;
        {
            QPointF p0(p.elementAt(0).x, p.elementAt(0).y);
            QPointF p1(p.elementAt(1).x, p.elementAt(1).y);
            qreal dx = p1.x() - p0.x(), dy = p1.y() - p0.y();
            qreal len = std::sqrt(dx * dx + dy * dy);
            if (len >= 24.0) {
                best_len = len;
                a = p0;
                b = p1;
            }
        }
        if (best_len == 0) {
            for (int i = 1; i < p.elementCount(); ++i) {
                QPointF p0(p.elementAt(i - 1).x, p.elementAt(i - 1).y);
                QPointF p1(p.elementAt(i).x, p.elementAt(i).y);
                qreal dx = p1.x() - p0.x(), dy = p1.y() - p0.y();
                qreal len = std::sqrt(dx * dx + dy * dy);
                if (len > best_len) {
                    best_len = len;
                    a = p0;
                    b = p1;
                }
            }
        }
        if (best_len < 16.0)
            return;
        QPointF mid((a.x() + b.x()) / 2.0, (a.y() + b.y()) / 2.0);
        QPointF dir(b.x() - a.x(), b.y() - a.y());
        qreal dlen = std::sqrt(dir.x() * dir.x() + dir.y() * dir.y());
        QPointF perp(-dir.y() / dlen, dir.x() / dlen);
        constexpr qreal kSlashHalf = 5.0;
        QPointF s1(mid.x() + perp.x() * kSlashHalf - dir.x() / dlen * kSlashHalf,
                   mid.y() + perp.y() * kSlashHalf - dir.y() / dlen * kSlashHalf);
        QPointF s2(mid.x() - perp.x() * kSlashHalf + dir.x() / dlen * kSlashHalf,
                   mid.y() - perp.y() * kSlashHalf + dir.y() / dlen * kSlashHalf);
        QPen slash_pen(pen().color(), pen().widthF());
        slash_pen.setCosmetic(true);
        painter->setPen(slash_pen);
        painter->drawLine(s1, s2);
        painter->setPen(QColor(220, 220, 220));
        QFont f = painter->font();
        f.setPointSizeF(9.0);
        painter->setFont(f);
        QPointF label_pt(mid.x() + perp.x() * 9.0 - 4.0, mid.y() + perp.y() * 9.0 + 4.0);
        painter->drawText(label_pt, QString::number(m_width));
    }

  protected:
    // Defined in canvas.cpp — they need the full CanvasLayer type.
    void hoverEnterEvent(QGraphicsSceneHoverEvent *event) override;
    void hoverMoveEvent(QGraphicsSceneHoverEvent *event) override;
    void hoverLeaveEvent(QGraphicsSceneHoverEvent *event) override;

    void contextMenuEvent(QGraphicsSceneContextMenuEvent *event) override {
        if (!m_state)
            return;
        QMenu menu;
        QAction *aliasAct = menu.addAction(QStringLiteral("Set Net Alias..."));
        QAction *chosen = menu.exec(event->screenPos());
        if (chosen == aliasAct) {
            bool ok = false;
            QString current = m_state->net_alias(m_source_key);
            QString text =
                QInputDialog::getText(nullptr, QStringLiteral("Net Alias"),
                                      QStringLiteral("Signal name for %1 (empty resets to default):")
                                          .arg(m_source_key),
                                      QLineEdit::Normal, current, &ok);
            if (ok) {
                m_state->set_alias(m_source_key, text.trimmed());
            }
        }
        event->accept();
    }

  private:
    QString m_source_key;
    QString m_target_key;
    QString m_net_key;
    AppState *m_state = nullptr;
    CanvasLayer *m_layer = nullptr;
    int m_width = 1;
    bool m_net_hover = false;
    bool m_net_dimmed = false;
    QVector<QPointF> m_waypoints;
};

// --- PortPinItem ------------------------------------------------------------

class PortPinItem : public QGraphicsItem {
  public:
    PortPinItem(const QString &name, int direction, int width, PinSide side, InstanceItem *parent);
    ~PortPinItem() override;

    void setSlot(int slot_index) {
        m_slot = slot_index;
        prepareGeometryChange();
        update();
    }

    void setKey(const QString &k) { m_key = k; }
    QString key() const { return m_key; }
    int direction() const { return m_direction; }
    int width() const { return m_width; }
    QString portName() const { return m_name; }
    PinSide side() const { return m_side; }

    void setWireTool(WireTool *wt) { m_wire_tool = wt; }
    // The pin leaves the canvas: the tool must not use it any more.
    void detachWireTool();
    void setArmedState(bool armed) {
        if (m_armed_state != armed) {
            m_armed_state = armed;
            update();
        }
    }
    bool armedState() const { return m_armed_state; }

    virtual QPointF tipScenePos() const;
    // Layer access for net-hover; instance pins reach it via their parent,
    // TopPortItem overrides with its own pointer. Bodies in canvas.cpp.
    virtual CanvasLayer *canvasLayer() const;

    void flashRed(int ms = 500);

    QRectF boundingRect() const override;
    QPainterPath shape() const override;
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *) override;

  protected:
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseMoveEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent *event) override;
    void contextMenuEvent(QGraphicsSceneContextMenuEvent *event) override;
    // Shift + hover on a pin lights its whole net, same as on a wire.
    void hoverEnterEvent(QGraphicsSceneHoverEvent *event) override;
    void hoverMoveEvent(QGraphicsSceneHoverEvent *event) override;
    void hoverLeaveEvent(QGraphicsSceneHoverEvent *event) override;

    QString m_name;
    QString m_key;
    int m_direction;
    int m_width;
    PinSide m_side;
    InstanceItem *m_parent;
    int m_slot = 0;
    WireTool *m_wire_tool = nullptr;
    bool m_flash = false;
    std::unique_ptr<QObject> m_flash_guard; // its end stops the flash timer
    bool m_armed_state = false;
};

// --- BundlePinItem ---------------------------------------------------------

class BundlePinItem : public PortPinItem {
  public:
    BundlePinItem(const QString &bundle_name, PinSide side, bool header, int member_count, InstanceItem *parent)
        : PortPinItem(bundle_name, -1, 0, side, parent), m_header(header), m_member_count(member_count) {
        setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    }

    QRectF boundingRect() const override;
    QPainterPath shape() const override;
    QPointF tipScenePos() const override;
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *) override;

  protected:
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseMoveEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent *event) override;

  private:
    bool m_header;
    int m_member_count;
    QPointF m_press_scene;
    QPointF m_parent_start;
    bool m_dragged = false;
};

// --- GroupHullItem ----------------------------------------------------------

class InstanceItem;

/// The "bubble" around an expanded group's members: translucent hull with
/// the group name and a '−' button that collapses the group down to its
/// boundary ports. Purely visual — only the title strip and button take
/// clicks, so wiring and rubber-band selection work through the interior.
class GroupHullItem : public QGraphicsItem {
  public:
    GroupHullItem(AppState *state, const QString &group)
        : m_state(state), m_group(group) {
        setZValue(-5); // behind wires, instances, pins
        setAcceptedMouseButtons(Qt::LeftButton);
    }

    void setMembers(const QVector<QGraphicsItem *> &members) {
        m_members = members;
        refreshGeometry();
    }

    // Track member drags: hull follows the union of member rects.
    void refreshGeometry() {
        QRectF r;
        for (auto *it : m_members) {
            QRectF b = it->sceneBoundingRect();
            r = r.isNull() ? b : r.united(b);
        }
        r.adjust(-kGroupHullPadding, -kGroupHullPadding - kGroupHullTitleHeight,
                 kGroupHullPadding, kGroupHullPadding);
        if (r != m_rect) {
            prepareGeometryChange();
            m_rect = r;
        }
        update();
    }

    QRectF boundingRect() const override { return m_rect; }

    QPainterPath shape() const override {
        QPainterPath p;
        p.addRect(glyphRect());
        p.addRect(titleRect());
        return p;
    }

    void paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *) override {
        if (m_rect.isNull())
            return;
        painter->setRenderHint(QPainter::Antialiasing);
        QPen border(QColor(170, 140, 220, 140), 1.4, Qt::DashLine);
        border.setCosmetic(true);
        painter->setPen(border);
        painter->setBrush(QColor(170, 140, 220, 14));
        painter->drawRoundedRect(m_rect, 10, 10);

        QFont f = painter->font();
        f.setBold(true);
        painter->setFont(f);
        painter->setPen(QColor(196, 176, 232));
        painter->drawText(titleRect(), Qt::AlignLeft | Qt::AlignVCenter,
                          painter->fontMetrics().elidedText(m_group, Qt::ElideRight, 200));

        QRectF g = glyphRect();
        painter->setPen(QPen(QColor(170, 140, 220, 180), 1.0));
        painter->setBrush(QColor(46, 42, 58));
        painter->drawRoundedRect(g, 4, 4);
        painter->setPen(QColor(226, 228, 232));
        painter->drawText(g, Qt::AlignCenter, QStringLiteral("−"));
    }

  protected:
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && glyphRect().contains(event->pos())) {
            // Collapse rebuilds the canvas and deletes THIS item — defer.
            AppState *st = m_state;
            const QString grp = m_group;
            QTimer::singleShot(0, [st, grp]() { st->set_group_collapsed(grp, true); });
            event->accept();
            return;
        }
        event->ignore();
    }

  private:
    QRectF glyphRect() const {
        return QRectF(m_rect.right() - 26, m_rect.top() + 5, 18, 18);
    }
    QRectF titleRect() const {
        return QRectF(m_rect.left() + 10, m_rect.top() + 2, 210, kGroupHullTitleHeight);
    }

    AppState *m_state;
    QString m_group;
    QVector<QGraphicsItem *> m_members;
    QRectF m_rect;
};

// --- InstanceItem -----------------------------------------------------------

class InstanceItem : public QGraphicsRectItem {
  public:
    InstanceItem(AppState *state, const QString &name, const QString &module, QGraphicsItem *parent = nullptr)
        : QGraphicsRectItem(0, 0, kMinInstanceWidth, kInstanceHeaderHeight + kMinInstanceBodyHeight, parent),
          m_state(state), m_name(name), m_module(module) {
        // The name of the block for a tool that reads the scene, for example
        // a test of the application. The user does not see it.
        setData(Qt::AccessibleTextRole, name);
        setFlags(QGraphicsItem::ItemIsMovable | QGraphicsItem::ItemIsSelectable |
                 QGraphicsItem::ItemSendsGeometryChanges);
        setAcceptedMouseButtons(Qt::LeftButton);
        layoutPins();
    }

    QString instanceName() const { return m_name; }
    AppState *state() const { return m_state; }
    void setInstanceName(const QString &n) {
        m_name = n;
        setData(Qt::AccessibleTextRole, n);
    }
    void setModuleRef(const QString &m) { m_module = m; }
    // The text for the module on the block: for a gate its operation, not
    // the module name with the "$".
    QString moduleLabel() const { return m_state->module_label(m_module); }
    int width() const { return m_width; }

    void setWireTool(WireTool *wt) {
        m_wire_tool = wt;
        for (auto *pin : m_pins) {
            pin->setWireTool(wt);
        }
    }

    void setCanvasLayer(CanvasLayer *layer) { m_canvas_layer = layer; }
    CanvasLayer *canvasLayer() const { return m_canvas_layer; }

    QPointF portAnchorScenePos(const QString &port_name) const {
        auto it = m_port_anchor.find(port_name);
        if (it == m_port_anchor.end()) {
            return mapToScene(rect().center());
        }
        return it.value()->tipScenePos();
    }

    // The pin/header item a port resolves to. Collapsed bundle members all
    // return the same header item; expanded members return their own pins.
    // Used to merge a collapsed bundle's wires into one bus by identity.
    const void *portAnchorItem(const QString &port_name) const {
        auto it = m_port_anchor.find(port_name);
        return (it == m_port_anchor.end()) ? nullptr : static_cast<const void *>(it.value());
    }

    void toggleBundleExpanded(const QString &bundle);

    const QSet<QString> &expandedBundles() const { return m_expanded_bundles; }
    void setExpandedBundles(const QSet<QString> &bundles) {
        m_expanded_bundles = bundles;
        relayoutPins();
    }

    bool bundleExpanded(const QString &bundle) const { return m_expanded_bundles.contains(bundle); }

    // Max pixel width a pin label may occupy on the given side before
    // eliding. Computed in layoutPins; prevents left/right labels from
    // overlapping now that instance width is capped at kMaxInstanceWidth.
    int labelBudget(PinSide side) const {
        return (side == PinSide::Left) ? m_left_label_budget : m_right_label_budget;
    }

    void relayoutPins() {
        // A connection comes from the mouse handler of a pin, and that pin
        // can be one of these. So take the pins out of the scene now, and
        // delete them when the handler is complete.
        for (auto *pin : m_pins) {
            pin->detachWireTool();
            scene()->removeItem(pin);
        }
        QTimer::singleShot(0, [old = std::move(m_pins)]() { qDeleteAll(old); });
        m_pins.clear();
        layoutPins();
        update();
    }

    // Start of a drag with the pointer: from here the block follows the
    // pointer with no column snap. Defined in items.cpp (needs CanvasLayer).
    void beginDrag();

    // End of a drag: put the block on its column, make the other blocks
    // clear of it, then write the positions to the model. Defined in
    // items.cpp (needs CanvasLayer).
    void commitDragPosition();

    void layoutPins();

    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *) override;

    // The +/- group-toggle button in the header's top-right corner.
    QRectF toggleGlyphRect() const {
        return QRectF(rect().right() - 26, rect().top() + 7, 18, 18);
    }

  protected:
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && m_state && m_state->is_group_block(m_name)
            && toggleGlyphRect().contains(event->pos())) {
            // Expansion rebuilds the canvas and deletes THIS item — defer
            // past the event handler, capture by value.
            AppState *st = m_state;
            const QString grp = m_name;
            QTimer::singleShot(0, [st, grp]() { st->set_group_collapsed(grp, false); });
            event->accept();
            return;
        }
        // Shift-click edits the selection in place: drop this block if it's
        // selected, add it otherwise. (Ctrl/Cmd-click extends the selection
        // but Qt's movable-item handling never removes a single item.)
        if (event->button() == Qt::LeftButton
            && (event->modifiers() & Qt::ShiftModifier)) {
            setSelected(!isSelected());
            m_dragged = false;
            m_shift_click = true;
            event->accept();
            return;
        }
        if (event->button() == Qt::LeftButton) {
            m_dragged = false;
            m_shift_click = false;
        }
        QGraphicsRectItem::mousePressEvent(event);
    }

    void mouseMoveEvent(QGraphicsSceneMouseEvent *event) override {
        if (!m_dragged) {
            // A press that moves less than the threshold is a click: the
            // block stays in its place.
            const QPointF delta = event->scenePos() - event->buttonDownScenePos(Qt::LeftButton);
            if (delta.manhattanLength() < kClickThresholdPx) {
                return;
            }
            m_dragged = true;
            beginDrag();
        }
        QGraphicsRectItem::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QGraphicsSceneMouseEvent *event) override {
        // The press of a Shift-click made the selection. The handler of Qt
        // makes this block the only selected one, so it must not run.
        const bool shift_click = m_shift_click && !m_dragged && event->button() == Qt::LeftButton;
        if (!shift_click) {
            QGraphicsRectItem::mouseReleaseEvent(event);
        }
        if (event->button() != Qt::LeftButton) {
            return;
        }
        if (m_dragged) {
            commitDragPosition();
        } else {
            m_state->set_selected_instance(instanceAfterClick());
        }
        m_dragged = false;
        m_shift_click = false;
    }

    // The instance that the editor and the Chip View show after a click on
    // this block: this one, or another selected block when the click took
    // this one out of the selection.
    QString instanceAfterClick() const {
        if (isSelected() || !scene())
            return m_name;
        for (QGraphicsItem *it : scene()->selectedItems()) {
            if (auto *other = dynamic_cast<InstanceItem *>(it))
                return other->instanceName();
        }
        return QString();
    }

    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override;
    void contextMenuEvent(QGraphicsSceneContextMenuEvent *event) override;

  private:
    AppState *m_state;
    QString m_name;
    QString m_module;
    bool m_dragged = false;
    bool m_shift_click = false; // the press changed the selection with Shift
    std::vector<PortPinItem *> m_pins;
    QSet<QString> m_expanded_bundles;
    QHash<QString, PortPinItem *> m_port_anchor;
    WireTool *m_wire_tool = nullptr;
    CanvasLayer *m_canvas_layer = nullptr;
    int m_width = kMinInstanceWidth;
    int m_left_label_budget = kMinInstanceWidth;
    int m_right_label_budget = kMinInstanceWidth;
};

// --- TopPortItem ------------------------------------------------------------

class TopPortItem : public PortPinItem {
  public:
    TopPortItem(const QString &name, int direction, int width, PinSide side)
        : PortPinItem(name, direction, width, side, /*parent*/ nullptr) {
        setKey(NetKey::forTop(name));
        setAcceptedMouseButtons(Qt::LeftButton);
        // Selectable so rubber-band select + Delete can remove top ports.
        setFlag(QGraphicsItem::ItemIsSelectable, true);
    }

    void setLayer(CanvasLayer *layer) { m_layer = layer; }
    CanvasLayer *canvasLayer() const override { return m_layer; }
    // The edge X this port snaps to; dragging only changes Y.
    void setLockedX(qreal x) { m_locked_x = x; }
    qreal lockedX() const { return m_locked_x; }

    QPointF tipScenePos() const override { return mapToScene(QPointF(0, 0)); }

    QPainterPath shape() const override {
        QPainterPath p;
        // Match the instance-pin hit size (full slot height) — top ports are
        // the most common wiring target and deserve the forgiving box.
        qreal half = kPinSlotHeight / 2.0;
        p.addRect(QRectF(-half, -half, 2 * half, 2 * half));
        return p;
    }

    void contextMenuEvent(QGraphicsSceneContextMenuEvent *event) override;

    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *) override {
        painter->setRenderHint(QPainter::Antialiasing);

        // Label metrics first — the selection highlight hugs pin + text.
        QString label = portName();
        QString w = format_width(width());
        if (!w.isEmpty())
            label += w;
        QFont f = painter->font();
        f.setBold(true);
        label = QFontMetrics(f).elidedText(label, Qt::ElideMiddle, 300);
        const qreal text_w = QFontMetrics(f).horizontalAdvance(label);

        // Selection: rounded highlight behind the pin glyph and its label —
        // a list-row style fill + outline, distinct from the validation
        // square and the dashed wiring ring.
        if (option && (option->state & QStyle::State_Selected)) {
            const qreal hpad = 5.0;
            QRectF hl;
            if (side() == PinSide::Left) {
                hl = QRectF(-kPinShapeSize - 6 - text_w - hpad, -kPinSlotHeight / 2.0 + 2,
                            kPinShapeSize + 6 + text_w + 2 * hpad, kPinSlotHeight - 4);
            } else {
                hl = QRectF(-hpad, -kPinSlotHeight / 2.0 + 2,
                            kPinShapeSize + 6 + text_w + 2 * hpad, kPinSlotHeight - 4);
            }
            painter->setPen(QPen(QColor(66, 180, 244), 1.5));
            painter->setBrush(QColor(66, 180, 244, 45));
            painter->drawRoundedRect(hl, 5.0, 5.0);
        }

        // Validation marker + tooltip, same scheme as PortPinItem::paint.
        paintIssueRing(painter, QPointF(0, 0));

        if (armedState()) {
            painter->setBrush(Qt::NoBrush);
            QPen armed_pen(kWiringAccent, 2.5);
            armed_pen.setStyle(Qt::DashLine);
            painter->setPen(armed_pen);
            painter->drawEllipse(QPointF(0, 0), kPinShapeSize + 2, kPinShapeSize + 2);
        }

        QColor c = (direction() == 0) ? QColor(140, 200, 140) : QColor(200, 160, 110);
        painter->setBrush(c);
        painter->setPen(QPen(QColor(30, 30, 30), 1));
        QPolygonF poly;
        if (side() == PinSide::Left) {
            poly << QPointF(-kPinShapeSize, -kPinShapeSize / 2.0) << QPointF(0, 0)
                 << QPointF(-kPinShapeSize, kPinShapeSize / 2.0);
        } else {
            poly << QPointF(0, -kPinShapeSize / 2.0) << QPointF(kPinShapeSize, 0) << QPointF(0, kPinShapeSize / 2.0);
        }
        painter->drawPolygon(poly);

        painter->setFont(f);
        painter->setPen(QColor(220, 220, 220));
        if (side() == PinSide::Left) {
            painter->drawText(QRectF(-300 - kPinShapeSize - 6, -kPinSlotHeight / 2.0, 300, kPinSlotHeight),
                              Qt::AlignRight | Qt::AlignVCenter, label);
        } else {
            painter->drawText(QRectF(kPinShapeSize + 6, -kPinSlotHeight / 2.0, 300, kPinSlotHeight),
                              Qt::AlignLeft | Qt::AlignVCenter, label);
        }
    }

    QRectF boundingRect() const override {
        // United with the disc box so the selection fill / armed halo
        // (radius kPinShapeSize + 4) stays inside the rect.
        constexpr qreal r = kPinShapeSize + 6;
        const QRectF disc(-r, -r, 2 * r, 2 * r);
        if (side() == PinSide::Left) {
            return QRectF(-300 - kPinShapeSize - 6, -kPinSlotHeight / 2.0, 300 + kPinShapeSize + 6, kPinSlotHeight)
                .united(disc);
        }
        return QRectF(0, -kPinSlotHeight / 2.0, kPinShapeSize + 6 + 300, kPinSlotHeight).united(disc);
    }

  private:
    // Defined in items.cpp — needs the full CanvasLayer type for state().
    void paintIssueRing(QPainter *painter, const QPointF &center);

  public:

  protected:
    // Click arms/commits a wire (base behavior); drag repositions the port
    // vertically along its edge. Defined in canvas.cpp (needs CanvasLayer).
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseMoveEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent *event) override;

  private:
    CanvasLayer *m_layer = nullptr;
    qreal m_locked_x = 0;
    QPointF m_press_scene;
    qreal m_start_y = 0;
    bool m_moved = false;
    bool m_pressed = false; // a press that the release makes a click of
    // Other selected top ports riding along in a group drag: (port, start Y).
    QVector<QPair<TopPortItem *, qreal>> m_drag_group;
};

} // namespace hdlc
