// Canvas layer: WireTool (interactive wiring), CanvasView (zoom/pan/drops),
// CanvasLayer (scene <-> AppState sync + routing planner).
//
// Class declarations + inline methods. Heavier out-of-line method bodies for
// WireTool (compatibilityError / tryCommit / onPin*) live in canvas.cpp.

#pragma once

#include "canvas_constants.h"
#include "items.h"

#include <QAction>
#include <QByteArray>
#include <QCursor>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFocusEvent>
#include <QGraphicsPathItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QHash>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPoint>
#include <QPointF>
#include <QRectF>
#include <QScrollBar>
#include <QSet>
#include <QStringList>
#include <QStringLiteral>
#include <QToolTip>
#include <QVBoxLayout>
#include <QVector>
#include <QWheelEvent>
#include <algorithm>
#include <climits>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

namespace hdlc {

// Add the menus "Basic Logic" and "Vector Logic" to `menu`, with one entry
// for each built-in gate. `place` gets the module name of the chosen gate.
inline void add_gate_menus(QMenu *menu, AppState *state, const std::function<void(const QString &)> &place) {
    QMenu *basic = menu->addMenu(QStringLiteral("Basic Logic"));
    QMenu *vector = menu->addMenu(QStringLiteral("Vector Logic"));
    const int count = state->gate_count();
    for (int i = 0; i < count; ++i) {
        const QString module = state->gate_name(i);
        QMenu *group = state->gate_is_vector(i) ? vector : basic;
        QObject::connect(group->addAction(state->gate_label(i)), &QAction::triggered, group,
                         [place, module]() { place(module); });
    }
}

// --- WireTool ---------------------------------------------------------------

class WireTool {
  public:
    WireTool(AppState *state, QGraphicsScene *scene) : m_state(state), m_scene(scene) {}

    void onPinPressed(PortPinItem *pin, const QPointF &scene_pos);
    void onPinDragMove(const QPointF &scene_pos);
    void onPinReleased(const QPointF &scene_pos);
    // Armed pin clicked onto an existing wire: join the armed pin to that
    // wire's net (via any pin key on the net). No-op when not armed.
    void onWirePressed(const QString &net_pin_key);

    // Take the pin off its net; the other pins of the net stay connected.
    void disconnectPin(const QString &key);

    void cancel();
    void notifyPinDestroyed(PortPinItem *pin) {
        if (m_armed == pin)
            m_armed = nullptr;
    }
    PortPinItem *armed() const { return m_armed; }
    QGraphicsItem *provisionalItem() const { return m_provisional; }
    void updateProvisional(const QPointF &scene_pos) { onPinDragMove(scene_pos); }

  private:
    bool tryCommit(PortPinItem *src, PortPinItem *dst);
    void createProvisional(PortPinItem *from, const QPointF &scene_pos);
    void clearProvisional();

    AppState *m_state;
    QGraphicsScene *m_scene;
    PortPinItem *m_armed = nullptr;
    QGraphicsPathItem *m_provisional = nullptr;
    QPointF m_press_pos;
    bool m_sticky_after_commit = false;
};

// --- CanvasView -------------------------------------------------------------

class CanvasView : public QGraphicsView {
  public:
    CanvasView(QGraphicsScene *scene, AppState *state, QWidget *parent = nullptr)
        : QGraphicsView(scene, parent), m_state(state) {
        setRenderHint(QPainter::Antialiasing);
        // Region-based update modes (Minimal/BoundingRect) repaint only the
        // union of items' self-reported boundingRects. Anything painted outside
        // a boundingRect (wire width markers on the port stub) or overlapping
        // items whose state changes (selection blue, net-hover) leak stale
        // pixels. Repaint the visible viewport on change instead — this is
        // paint-only; the incremental wire replanning is untouched and a
        // schematic viewport is cheap to raster.
        setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
        setDragMode(QGraphicsView::RubberBandDrag);
        setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
        setResizeAnchor(QGraphicsView::AnchorViewCenter);
        setAcceptDrops(true);
        viewport()->setAcceptDrops(true);
        setFocusPolicy(Qt::StrongFocus);
    }

    void setWireTool(WireTool *wt) { m_wire_tool = wt; }
    void setCanvasLayer(CanvasLayer *layer) { m_canvas_layer = layer; }

    // Add an instance of a library module at a scene position. Returns
    // false when the model refused the instance.
    bool placeModule(const QString &module, const QPointF &scene_pos);
    // Same, at the middle of the visible canvas (Library double-click).
    bool placeModuleAtCenter(const QString &module) {
        return placeModule(module, mapToScene(viewport()->rect().center()));
    }

    void zoomToFit() {
        if (!scene())
            return;
        QRectF r = scene()->itemsBoundingRect();
        if (r.isEmpty())
            return;
        fitInView(r.adjusted(-80, -80, 80, 80), Qt::KeepAspectRatio);
        qreal s = transform().m11();
        qreal clamped = std::clamp(s, kZoomMin, kZoomMax);
        if (clamped != s) {
            scale(clamped / s, clamped / s);
            // The design does not fit at the zoom limit. scale() keeps the
            // point under the pointer in its place (AnchorUnderMouse), so
            // put the middle of the design in the middle of the view again.
            centerOn(r.center());
        }
        m_zoom = clamped;
    }

  protected:
    void keyPressEvent(QKeyEvent *event) override {
        if (event->key() == Qt::Key_Shift)
            setNetHighlightKey(true);
        if (event->key() == Qt::Key_Escape) {
            if (m_wire_tool)
                m_wire_tool->cancel();
            if (scene())
                scene()->clearSelection();
            // Keep AppState in sync — otherwise the editor panel keeps
            // showing the deselected instance.
            m_state->set_selected_instance(QString());
            event->accept();
            return;
        }
        if ((event->key() == Qt::Key_F && event->modifiers() == Qt::NoModifier) ||
            (event->key() == Qt::Key_0 && (event->modifiers() & Qt::ControlModifier))) {
            zoomToFit();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Backspace || event->key() == Qt::Key_Delete) {
            QVector<QPair<QString, QString>> wires_to_clear;
            QVector<QString> instances_to_remove;
            QVector<QString> top_ports_to_remove;
            if (auto *s = scene()) {
                for (QGraphicsItem *it : s->selectedItems()) {
                    if (auto *wire = dynamic_cast<WireItem *>(it)) {
                        NetKey k = NetKey::parse(wire->targetKey());
                        if (k.valid && !k.is_top) {
                            wires_to_clear.append({k.instance, k.port});
                        }
                    } else if (auto *top = dynamic_cast<TopPortItem *>(it)) {
                        top_ports_to_remove.append(top->portName());
                    } else if (auto *inst = dynamic_cast<InstanceItem *>(it)) {
                        instances_to_remove.append(inst->instanceName());
                    }
                }
            }
            bool did_something = false;
            // Batch so one Delete of more than one item is one undo step.
            // The loops use names only, so a canvas rebuild in the batch
            // (remove_top_port sends project_loaded) is safe.
            const bool batch =
                wires_to_clear.size() + top_ports_to_remove.size() + instances_to_remove.size() > 1;
            if (batch)
                m_state->begin_batch();
            for (const auto &p : wires_to_clear) {
                if (m_state->clear_port_map_entry(p.first, p.second)) {
                    did_something = true;
                }
            }
            for (const QString &name : top_ports_to_remove) {
                if (m_state->remove_top_port(name)) {
                    did_something = true;
                }
            }
            for (const QString &name : instances_to_remove) {
                if (m_state->remove_instance(name)) {
                    did_something = true;
                }
            }
            if (batch)
                m_state->end_batch();
            if (did_something) {
                event->accept();
                return;
            }
        }
        QGraphicsView::keyPressEvent(event);
    }

    void keyReleaseEvent(QKeyEvent *event) override {
        if (event->key() == Qt::Key_Shift)
            setNetHighlightKey(false);
        QGraphicsView::keyReleaseEvent(event);
    }

    // The view gets no key release after it loses the focus, so the net
    // highlight must not stay.
    void focusOutEvent(QFocusEvent *event) override {
        setNetHighlightKey(false);
        QGraphicsView::focusOutEvent(event);
    }

    // A trackpad gives the distance in pixels. The canvas then moves by that
    // distance, with the fingers. The scroll bars would make a step of a
    // mouse wheel from it, which is about three times as far.
    void wheelEvent(QWheelEvent *event) override {
        const QPoint pixels = event->pixelDelta();
        if (event->modifiers() & Qt::ControlModifier) {
            event->accept();
            // The scroll that goes on after the fingers left the trackpad
            // must not zoom.
            if (event->phase() == Qt::ScrollMomentum)
                return;
            const double delta = pixels.isNull() ? event->angleDelta().y() : pixels.y() * kTrackpadZoomSpeed;
            if (delta != 0)
                zoomBy(std::pow(kZoomStep, delta / 120.0));
        } else if (!pixels.isNull()) {
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() - pixels.x());
            verticalScrollBar()->setValue(verticalScrollBar()->value() - pixels.y());
            event->accept();
        } else {
            QGraphicsView::wheelEvent(event);
        }
    }

    // Trackpad pinch. Qt delivers it to the viewport as a native gesture;
    // value() is the incremental scale change of this event.
    bool viewportEvent(QEvent *event) override {
        if (event->type() == QEvent::NativeGesture) {
            auto *gesture = static_cast<QNativeGestureEvent *>(event);
            if (gesture->gestureType() == Qt::ZoomNativeGesture) {
                zoomBy(1.0 + gesture->value());
                event->accept();
                return true;
            }
        }
        return QGraphicsView::viewportEvent(event);
    }

    // A right click on the empty canvas offers the built-in gates. The gate
    // goes where the pointer is. A right click on an item is for the menu
    // of that item.
    void contextMenuEvent(QContextMenuEvent *event) override {
        if (itemAt(event->pos()) != nullptr || !m_state->has_project()) {
            QGraphicsView::contextMenuEvent(event);
            return;
        }
        const QPointF at = mapToScene(event->pos());
        QMenu menu;
        add_gate_menus(&menu, m_state, [this, at](const QString &module) { placeModule(module, at); });
        menu.exec(event->globalPos());
        event->accept();
    }

    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::MiddleButton) {
            m_panAnchor = event->position().toPoint();
            m_panning = true;
            setCursor(Qt::ClosedHandCursor);
            event->accept();
            return;
        }
        QGraphicsItem *hit = itemAt(event->pos());
        // The provisional wire follows the cursor in click-click wiring mode;
        // it must not count as a "real" item under the click.
        if (m_wire_tool && hit == m_wire_tool->provisionalItem())
            hit = nullptr;
        bool empty_click = event->button() == Qt::LeftButton && hit == nullptr;
        // Armed wiring: a click that lands on anything other than a pin or a
        // wire (instance body, label, ...) can't complete the connection —
        // cancel instead of leaving the provisional line dangling.
        if (m_wire_tool && m_wire_tool->armed() && event->button() == Qt::LeftButton
            && hit != nullptr && dynamic_cast<PortPinItem *>(hit) == nullptr
            && dynamic_cast<WireItem *>(hit) == nullptr) {
            m_wire_tool->cancel();
        }
        QGraphicsView::mousePressEvent(event);
        if (empty_click) {
            if (m_wire_tool && m_wire_tool->armed())
                m_wire_tool->cancel();
            m_state->set_selected_instance(QString());
        }
    }

    void mouseMoveEvent(QMouseEvent *event) override {
        if (m_panning) {
            QPoint delta = event->position().toPoint() - m_panAnchor;
            m_panAnchor = event->position().toPoint();
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta.x());
            verticalScrollBar()->setValue(verticalScrollBar()->value() - delta.y());
            event->accept();
            return;
        }
        QGraphicsView::mouseMoveEvent(event);
        // Click-click wiring: keep the provisional line tracking the cursor
        // between the arming click and the closing click, and show a
        // crosshair so wiring mode is unmistakable.
        const bool wiring = m_wire_tool && m_wire_tool->armed();
        if (wiring)
            m_wire_tool->updateProvisional(mapToScene(event->position().toPoint()));
        if (wiring != m_wiring_cursor) {
            m_wiring_cursor = wiring;
            if (wiring) {
                viewport()->setCursor(Qt::CrossCursor);
            } else {
                viewport()->unsetCursor();
            }
        }
    }

    void mouseReleaseEvent(QMouseEvent *event) override {
        if (event->button() == Qt::MiddleButton && m_panning) {
            m_panning = false;
            unsetCursor();
            event->accept();
            return;
        }
        QGraphicsView::mouseReleaseEvent(event);
    }

    void dragEnterEvent(QDragEnterEvent *event) override {
        if (event->mimeData()->hasFormat(QString::fromLatin1(kModuleMimeType))) {
            event->acceptProposedAction();
        }
    }

    void dragMoveEvent(QDragMoveEvent *event) override {
        if (event->mimeData()->hasFormat(QString::fromLatin1(kModuleMimeType))) {
            event->acceptProposedAction();
        }
    }

    void dropEvent(QDropEvent *event) override;

    // One hint line in the middle of an empty canvas: the next step the
    // user must take. Painted in viewport coordinates so zoom and pan do
    // not move it.
    void drawForeground(QPainter *painter, const QRectF &rect) override {
        QGraphicsView::drawForeground(painter, rect);
        QString hint;
        if (!m_state->has_project()) {
            hint = QStringLiteral("Create a design (File \u2192 New) or open one (File \u2192 Open)");
        } else if (m_state->instance_count() > 0) {
            return;
        } else if (m_state->library_module_count() == 0) {
            hint = QStringLiteral("Add your HDL sources: File \u2192 Add HDL Source or Add HDL Folder");
        } else {
            hint = QStringLiteral("Drag a module from the Library onto the canvas, or double-click it");
        }
        painter->save();
        painter->resetTransform();
        QFont f = painter->font();
        f.setPointSize(15);
        painter->setFont(f);
        painter->setPen(QColor(255, 255, 255, 110));
        painter->drawText(viewport()->rect(), Qt::AlignCenter, hint);
        painter->restore();
    }

    void drawBackground(QPainter *painter, const QRectF &rect) override {
        QGraphicsView::drawBackground(painter, rect);
        // Subtle dot grid on the wire-lane pitch — enough texture to judge
        // alignment, dim enough to disappear behind content. Skipped when
        // zoomed out far enough that dots would blur into noise.
        if (m_zoom >= 0.55) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(255, 255, 255, 14));
            const qreal step = 4.0 * kWireLaneStep;
            qreal x0 = std::floor(rect.left() / step) * step;
            qreal y0 = std::floor(rect.top() / step) * step;
            for (qreal x = x0; x <= rect.right(); x += step) {
                for (qreal y = y0; y <= rect.bottom(); y += step) {
                    painter->drawRect(QRectF(x - 0.75, y - 0.75, 1.5, 1.5));
                }
            }
        }
        // Faint guides at column centers so the snap target is visible.
        QPen pen(QColor(255, 255, 255, 10));
        pen.setCosmetic(true);
        painter->setPen(pen);
        int c0 = static_cast<int>(std::floor(rect.left() / kColumnPitch));
        int c1 = static_cast<int>(std::ceil(rect.right() / kColumnPitch));
        for (int c = c0; c <= c1; ++c) {
            qreal x = c * static_cast<qreal>(kColumnPitch);
            painter->drawLine(QPointF(x, rect.top()), QPointF(x, rect.bottom()));
        }
    }

  private:
    // Shift is the net highlight key. Tell the layer that the key changed
    // state while the pointer did not move. Body in canvas.cpp (needs the
    // full CanvasLayer type).
    void setNetHighlightKey(bool held);

    // Multiply the zoom by `factor`, clamped to [kZoomMin, kZoomMax].
    void zoomBy(double factor) {
        double new_scale = std::clamp(m_zoom * factor, kZoomMin, kZoomMax);
        if (new_scale == m_zoom)
            return;
        scale(new_scale / m_zoom, new_scale / m_zoom);
        m_zoom = new_scale;
    }

    AppState *m_state;
    QPoint m_panAnchor;
    bool m_panning = false;
    double m_zoom = 1.0;
    WireTool *m_wire_tool = nullptr;
    bool m_wiring_cursor = false;
    CanvasLayer *m_canvas_layer = nullptr;
};

// --- CanvasLayer ------------------------------------------------------------

class CanvasLayer {
  public:
    CanvasLayer(QGraphicsScene *scene, AppState *state) : m_scene(scene), m_state(state), m_wire_tool(state, scene) {}

    WireTool *wireTool() { return &m_wire_tool; }
    AppState *state() const { return m_state; }

    // `new_design`: the blocks are of another design, so nothing of the
    // view of the last one stays.
    void rebuild(bool new_design = false) {
        for (auto it = m_items.constBegin(); it != m_items.constEnd(); ++it)
            m_open_bundles.insert(it.key(), it.value()->expandedBundles());
        if (new_design) {
            m_open_bundles.clear();
        }
        m_wire_tool.cancel();
        m_dragging = false; // the dragged items go away with the scene
        m_scene->clear(); // deletes hull items too — just drop the pointers
        m_items.clear();
        m_top_ports.clear();
        m_top_port_by_name.clear();
        m_wires.clear();
        m_junction_dots.clear();
        m_group_hulls.clear();
        int count = m_state->instance_count();
        for (int i = 0; i < count; ++i) {
            QString name = m_state->instance_name(i);
            QString module = m_state->instance_module(i);
            double x = m_state->instance_pos_x(i);
            double y = m_state->instance_pos_y(i);
            auto *item = new InstanceItem(m_state, name, module);
            item->setWireTool(&m_wire_tool);
            m_scene->addItem(item);
            m_items.insert(name, item);
            // The item gets its position before it knows the layer.
            // itemChange puts X on the column grid with no layer. With the
            // layer, each setPos routes all wires and sets the scene
            // rectangle for the blocks that are there so far. That smaller
            // rectangle moved a view that showed a place outside it.
            item->setPos(x, y);
            item->setCanvasLayer(this);
        }
        rebuildTopPorts();
        rebuildWires();
        rebuildGroupHulls();
        QString sel = m_state->selected_instance();
        if (!sel.isEmpty()) {
            refreshSelectionHighlight();
        }
    }

    // Open the port groups that were open before the last rebuild. Call it
    // after settleAll: an open group makes its block higher, and the new
    // height must not move the other blocks in the model.
    void restoreOpenBundles() {
        bool any = false;
        for (auto it = m_items.constBegin(); it != m_items.constEnd(); ++it) {
            const QSet<QString> open = m_open_bundles.value(it.key());
            if (open.isEmpty())
                continue;
            it.value()->setExpandedBundles(open);
            any = true;
        }
        if (any) {
            replanWires();
            updateGroupHulls();
        }
    }

    // One hull per expanded visible group, wrapping its member items.
    void rebuildGroupHulls() {
        for (auto *h : m_group_hulls) {
            m_scene->removeItem(h);
            delete h;
        }
        m_group_hulls.clear();
        const int n = m_state->group_count();
        for (int i = 0; i < n; ++i) {
            if (!m_state->group_expanded_visible(i))
                continue;
            QString gname = m_state->group_name(i);
            QVector<QGraphicsItem *> members;
            const QStringList names =
                m_state->group_hull_items(gname).split(QChar('\n'), Qt::SkipEmptyParts);
            for (const QString &nm : names) {
                if (auto *item = m_items.value(nm, nullptr))
                    members << item;
            }
            if (members.isEmpty())
                continue;
            auto *hull = new GroupHullItem(m_state, gname);
            m_scene->addItem(hull);
            hull->setMembers(members);
            m_group_hulls.push_back(hull);
        }
    }

    void updateGroupHulls() {
        for (auto *h : m_group_hulls)
            h->refreshGeometry();
    }

    int instanceColumn(InstanceItem *item) const {
        qreal cx = item->pos().x() + item->width() / 2.0;
        return static_cast<int>(std::round(cx / static_cast<qreal>(kColumnPitch)));
    }

    std::pair<int, int> columnBounds() const {
        if (m_items.isEmpty())
            return {0, 0};
        int lo = INT_MAX, hi = INT_MIN;
        for (auto it = m_items.constBegin(); it != m_items.constEnd(); ++it) {
            int c = instanceColumn(it.value());
            lo = std::min(lo, c);
            hi = std::max(hi, c);
        }
        return {lo, hi};
    }

    // Vertical range a top port may be dragged over: the placed modules'
    // bounding box. Falls back to the default stack span when empty.
    std::pair<qreal, qreal> topPortYBounds() const {
        if (m_items.isEmpty())
            return {-300.0, 300.0};
        qreal top = 1e18, bot = -1e18;
        for (auto it = m_items.constBegin(); it != m_items.constEnd(); ++it) {
            QRectF r = it.value()->sceneBoundingRect();
            top = std::min(top, r.top());
            bot = std::max(bot, r.bottom());
        }
        return {top, bot};
    }

    qreal clampTopPortY(qreal y) const {
        auto [top, bot] = topPortYBounds();
        return std::min(std::max(y, top), bot);
    }

    // Write the places of dragged top-level ports to the design, as one undo
    // step. rebuildTopPorts puts the ports there and not in the default stack.
    void placeTopPorts(const QVector<TopPortItem *> &ports) {
        m_state->begin_batch();
        for (TopPortItem *tp : ports)
            m_state->set_top_port_pos_y(tp->portName(), clampTopPortY(tp->pos().y()));
        m_state->end_batch();
        replanWires();
    }

    qreal topPortY(const QString &name, qreal default_y) const {
        return m_state->top_port_is_placed(name) ? clampTopPortY(m_state->top_port_pos_y(name)) : default_y;
    }

    void rebuildTopPorts() {
        for (auto *t : m_top_ports) {
            m_scene->removeItem(t);
            delete t;
        }
        m_top_ports.clear();
        m_top_port_by_name.clear();
        int n = m_state->top_port_count();
        std::vector<int> inputs, outputs;
        for (int i = 0; i < n; ++i) {
            int d = m_state->top_port_direction(i);
            if (d == 0)
                inputs.push_back(i);
            else
                outputs.push_back(i);
        }
        auto [col_lo, col_hi] = columnBounds();
        qreal in_x = (col_lo - 1) * static_cast<qreal>(kColumnPitch);
        qreal out_x = (col_hi + 1) * static_cast<qreal>(kColumnPitch);
        int in_total = static_cast<int>(inputs.size()) * kTopPortSpacing;
        int out_total = static_cast<int>(outputs.size()) * kTopPortSpacing;
        int in_y = -in_total / 2;
        int out_y = -out_total / 2;
        for (int i : inputs) {
            QString nm = m_state->top_port_name(i);
            auto *tp = new TopPortItem(nm, 0, m_state->top_port_width(i), PinSide::Left);
            qreal y = topPortY(nm, in_y);
            tp->setLockedX(in_x);
            tp->setLayer(this);
            tp->setPos(in_x, y);
            tp->setWireTool(&m_wire_tool);
            m_scene->addItem(tp);
            m_top_ports.push_back(tp);
            m_top_port_by_name.insert(nm, tp);
            in_y += kTopPortSpacing;
        }
        for (int i : outputs) {
            QString nm = m_state->top_port_name(i);
            auto *tp = new TopPortItem(nm, 1, m_state->top_port_width(i), PinSide::Right);
            qreal y = topPortY(nm, out_y);
            tp->setLockedX(out_x);
            tp->setLayer(this);
            tp->setPos(out_x, y);
            tp->setWireTool(&m_wire_tool);
            m_scene->addItem(tp);
            m_top_ports.push_back(tp);
            m_top_port_by_name.insert(nm, tp);
            out_y += kTopPortSpacing;
        }
    }

    struct Endpoint {
        QString key;
        QPointF pt;
        bool exits_right = false;
        int col = 0;
        const void *anchor = nullptr; // the pin/header item this resolves to
    };

    static int columnForX(qreal x) {
        return static_cast<int>(std::round(x / static_cast<qreal>(kColumnPitch)));
    }

    bool resolveEndpoint(const QString &key, Endpoint &out) const {
        out.key = key;
        NetKey k = NetKey::parse(key);
        if (!k.valid)
            return false;
        if (k.is_top) {
            auto *tp = m_top_port_by_name.value(k.port, nullptr);
            if (!tp)
                return false;
            out.pt = tp->tipScenePos();
            out.exits_right = (tp->side() == PinSide::Left);
            out.col = columnForX(out.pt.x());
            out.anchor = tp;
            return true;
        }
        auto *item = m_items.value(k.instance, nullptr);
        if (!item)
            return false;
        out.pt = item->portAnchorScenePos(k.port);
        out.anchor = item->portAnchorItem(k.port);
        QRectF r = item->sceneBoundingRect();
        out.exits_right = out.pt.x() >= r.center().x();
        out.col = columnForX(r.center().x());
        return true;
    }

    // Routing geometry (lane allocation, bridge planning, junction dots)
    // lives in Rust — src/routing.rs — reached via plan_routes_ffi /
    // resolve_clear_y_ffi below. The canvas only gathers pin positions and
    // module rects and applies the returned polylines.

    // Push-and-shove settlement after a drag or drop: `fixed` items keep
    // their exact (column-snapped) drop position; every other module in the
    // affected columns shifts the minimum distance that restores the module
    // gap, preserving vertical order. Applies the moves, persists every
    // changed position as one undo step, and replans wires.
    void settleAfterMove(const QList<InstanceItem *> &fixed) {
        rust::Vec<FfiColItem> items;
        QVector<InstanceItem *> by_id;
        for (auto it = m_items.constBegin(); it != m_items.constEnd(); ++it) {
            InstanceItem *ii = it.value();
            // Locked blocks are immovable for the shover, same as the
            // dragged selection.
            const bool is_fixed =
                fixed.contains(ii) || m_state->instance_locked(ii->instanceName());
            items.push_back(FfiColItem{static_cast<qint32>(by_id.size()),
                                       instanceColumn(ii), ii->pos().y(),
                                       ii->rect().height(), is_fixed});
            by_id.append(ii);
        }
        auto moves = legalize_columns_ffi(std::move(items), kMinModuleVerticalGap);
        m_state->begin_batch();
        for (const auto &mv : moves) {
            InstanceItem *ii = by_id[mv.id];
            ii->setPos(ii->pos().x(), mv.new_top);
            m_state->set_instance_position(ii->instanceName(), ii->pos().x(), mv.new_top);
        }
        for (auto *ii : fixed) {
            m_state->set_instance_position(ii->instanceName(), ii->pos().x(), ii->pos().y());
        }
        m_state->end_batch();
        replanWires();
    }

    // --- Drag of blocks with the pointer ---
    //
    // While a drag is in progress, a block follows the pointer with no
    // column snap, and only the wires of the moved blocks change: each is
    // one straight line between its two pins. The column snap, the push of
    // the other blocks and the routes of all wires are made one time, at
    // the release. Thus no other block and no other wire changes while the
    // pointer moves, and a move of the pointer costs no routing.

    bool dragging() const { return m_dragging; }

    void beginDrag() { m_dragging = true; }

    // The release: each dragged block goes to the nearest column, then
    // settleAfterMove moves the other blocks clear, writes the positions as
    // one undo step and routes the wires.
    void endDrag(const QList<InstanceItem *> &dragged) {
        // The drag is still in progress for these moves, so they route no
        // wires. settleAfterMove routes them one time.
        for (auto *ii : dragged) {
            const qreal x =
                instanceColumn(ii) * static_cast<qreal>(kColumnPitch) - ii->width() / 2.0;
            ii->setPos(x, ii->pos().y());
        }
        m_dragging = false;
        settleAfterMove(dragged);
    }

    // `item` moved during a drag. Each wire of the block becomes a straight
    // line between its pins. The junction dots of those nets are on routes
    // that are gone, so they hide; replanWires makes new dots at the release.
    void onInstanceDragged(InstanceItem *item) {
        const QString name = item->instanceName();
        QSet<QString> nets;
        for (auto *w : m_wires) {
            if (NetKey::parse(w->sourceKey()).instance != name &&
                NetKey::parse(w->targetKey()).instance != name)
                continue;
            Endpoint from, to;
            if (!resolveEndpoint(w->sourceKey(), from) || !resolveEndpoint(w->targetKey(), to))
                continue;
            w->setWaypoints({from.pt, to.pt});
            nets.insert(w->netKey());
        }
        for (auto *d : m_junction_dots) {
            if (nets.contains(d->netKey()))
                d->setVisible(false);
        }
        updateGroupHulls();
    }

    // Normalize the whole canvas: snap every block onto the column grid,
    // then per-column order-preserving legalization with nothing fixed —
    // overlaps (stale saved positions, group expand restoring members into
    // occupied space) resolve with minimal movement instead of cascading
    // push-shove. One undo step alongside whatever mutation triggered it.
    void settleAll() {
        rust::Vec<FfiColItem> items;
        QVector<InstanceItem *> by_id;
        QHash<InstanceItem *, QPointF> before;
        for (auto it = m_items.constBegin(); it != m_items.constEnd(); ++it) {
            InstanceItem *ii = it.value();
            before.insert(ii, ii->pos());
            const bool locked = m_state->instance_locked(ii->instanceName());
            const qreal cx = ii->pos().x() + ii->width() / 2.0;
            const int col = static_cast<int>(std::round(cx / static_cast<qreal>(kColumnPitch)));
            if (!locked) {
                // Locked blocks keep even off-grid manual positions.
                const qreal x = col * static_cast<qreal>(kColumnPitch) - ii->width() / 2.0;
                ii->setPos(x, ii->pos().y());
            }
            items.push_back(FfiColItem{static_cast<qint32>(by_id.size()), col, ii->pos().y(),
                                       ii->rect().height(), locked});
            by_id.append(ii);
        }
        auto moves = legalize_columns_ffi(std::move(items), kMinModuleVerticalGap);
        for (const auto &mv : moves) {
            InstanceItem *ii = by_id[mv.id];
            ii->setPos(ii->pos().x(), mv.new_top);
        }
        m_state->begin_batch();
        for (auto it = before.constBegin(); it != before.constEnd(); ++it) {
            InstanceItem *ii = it.key();
            if (ii->pos() != it.value())
                m_state->set_instance_position(ii->instanceName(), ii->pos().x(), ii->pos().y());
        }
        m_state->end_batch();
        rebuildTopPorts();
        replanWires();
        updateGroupHulls();
    }

    // "Optimize positions": relayer by signal flow (drivers left of loads),
    // minimize wire length, straighten runs. Rewrites every instance
    // position as one undo step.
    void optimizeLayout() {
        if (m_items.isEmpty())
            return;
        rust::Vec<FfiPlaceNode> nodes;
        rust::Vec<FfiPlaceEdge> edges;
        QVector<InstanceItem *> by_id;
        QHash<QString, int> id_of;
        QList<InstanceItem *> locked;
        for (auto it = m_items.constBegin(); it != m_items.constEnd(); ++it) {
            // Locked blocks sit out entirely: not re-placed, and edges to
            // them don't tug the rest of the layout.
            if (m_state->instance_locked(it.key())) {
                locked << it.value();
                continue;
            }
            id_of.insert(it.key(), by_id.size());
            nodes.push_back(FfiPlaceNode{static_cast<qint32>(by_id.size()),
                                         it.value()->rect().height()});
            by_id.append(it.value());
        }
        if (by_id.isEmpty())
            return;
        for (auto *w : m_wires) {
            auto pin_ref = [&](const QString &key, int &id, double &dy, int &dir) -> bool {
                NetKey k = NetKey::parse(key);
                if (!k.valid || k.is_top || !id_of.contains(k.instance))
                    return false;
                id = id_of.value(k.instance);
                InstanceItem *ii = by_id[id];
                dy = ii->portAnchorScenePos(k.port).y() - ii->pos().y();
                dir = m_state->pin_direction_code(NetKey::base(key));
                return true;
            };
            int fid = 0, tid = 0, fdir = -1, tdir = -1;
            double fdy = 0, tdy = 0;
            if (!pin_ref(w->sourceKey(), fid, fdy, fdir) ||
                !pin_ref(w->targetKey(), tid, tdy, tdir))
                continue;
            // Orient by the ELECTRICAL driver (the wire cache's "source" is
            // just whichever pin the port_map referenced — backward refs
            // would otherwise feed the layerer reversed edges). No clear
            // driver (load-to-load nets) → undirected: pulls, never layers.
            const bool src_drives = (fdir == 1 || fdir == 2);
            const bool dst_drives = (tdir == 1 || tdir == 2);
            if (dst_drives && !src_drives) {
                std::swap(fid, tid);
                std::swap(fdy, tdy);
            }
            const bool directed = src_drives != dst_drives;
            edges.push_back(FfiPlaceEdge{fid, fdy, tid, tdy, directed});
        }
        // Never spread wider than the design already is.
        QSet<int> current_cols;
        for (auto *ii : by_id)
            current_cols.insert(instanceColumn(ii));
        auto placed = optimize_positions_ffi(std::move(nodes), std::move(edges),
                                             kMinModuleVerticalGap,
                                             qMax(1, current_cols.size()));
        m_state->begin_batch();
        for (const auto &p : placed) {
            InstanceItem *ii = by_id[p.id];
            qreal x = p.col * static_cast<qreal>(kColumnPitch) - ii->width() / 2.0;
            ii->setPos(x, p.y);
            m_state->set_instance_position(ii->instanceName(), x, p.y);
        }
        // Clear any overlap between the fresh layout and locked blocks —
        // the locked ones stay, everything else shifts minimally. The
        // settle is in the batch, so the command stays one undo step.
        if (!locked.isEmpty())
            settleAfterMove(locked);
        rebuildTopPorts();
        replanWires();
        tidyTopPorts();
        m_state->end_batch();
        updateGroupHulls();
    }

    // Place each top port at the barycenter of the instance pins on its net,
    // then legalize per side (sorted, min spacing, clamped to the module
    // band). Runs after Tidy so ports follow the fresh instance placement
    // instead of keeping stale drag positions or the y=0-centered default
    // stack hovering above the design.
    void tidyTopPorts() {
        if (m_top_ports.empty() || m_wires.empty())
            return;
        QHash<QString, QVector<qreal>> pulls; // top-port name -> connected pin Ys
        for (auto *w : m_wires) {
            auto add = [&](const QString &top_key, const QString &pin_key) {
                NetKey t = NetKey::parse(top_key);
                if (!t.valid || !t.is_top)
                    return;
                NetKey p = NetKey::parse(pin_key);
                if (!p.valid || p.is_top)
                    return;
                if (InstanceItem *ii = m_items.value(p.instance, nullptr))
                    pulls[t.port].append(ii->portAnchorScenePos(p.port).y());
            };
            add(w->sourceKey(), w->targetKey());
            add(w->targetKey(), w->sourceKey());
        }

        const auto [band_top, band_bot] = topPortYBounds();
        for (PinSide side : {PinSide::Left, PinSide::Right}) {
            struct Entry {
                TopPortItem *tp;
                qreal want;
                qreal y = 0;
            };
            QVector<Entry> list;
            for (auto *tp : m_top_ports) {
                if (tp->side() != side)
                    continue;
                const QVector<qreal> ys = pulls.value(tp->portName());
                qreal want = tp->pos().y(); // unconnected: keep relative order
                if (!ys.isEmpty()) {
                    qreal sum = 0;
                    for (qreal v : ys)
                        sum += v;
                    want = sum / ys.size();
                }
                list.append({tp, want});
            }
            if (list.isEmpty())
                continue;
            std::stable_sort(list.begin(), list.end(),
                             [](const Entry &a, const Entry &b) { return a.want < b.want; });
            qreal prev = -1e18;
            for (auto &e : list) {
                qreal y = std::clamp(e.want, band_top, band_bot);
                y = std::max(y, prev + kTopPortSpacing);
                e.y = y;
                prev = y;
            }
            // Ran past the bottom of the band: shift the stack back up.
            const qreal over = prev - band_bot;
            if (over > 0)
                for (auto &e : list)
                    e.y -= over;
            for (auto &e : list) {
                m_state->set_top_port_pos_y(e.tp->portName(), e.y);
                e.tp->setPos(e.tp->lockedX(), e.y);
            }
        }
        replanWires();
    }

    void clearJunctionDots() {
        for (auto *d : m_junction_dots) {
            m_scene->removeItem(d);
            delete d;
        }
        m_junction_dots.clear();
    }

    static QString baseKey(const QString &key) { return NetKey::base(key); }

    // Net highlight: light up every wire of one net so fan-out is traceable.
    // `net` is a net key (WireItem::netKey). Empty key clears. Callers
    // outside this class use setPointerNet, setPointerPin and setShiftHeld,
    // which apply the Shift condition.
    void setHoveredNet(const QString &net) {
        if (m_hovered_net == net)
            return;
        m_hovered_net = net;
        for (auto *w : m_wires) {
            const bool on_net = !net.isEmpty() && w->netKey() == net;
            w->setNetHover(on_net);
            w->setNetDimmed(!net.isEmpty() && !on_net);
        }
    }

    // The pointer is on a wire of net `net` (a net key), or on no net (empty
    // key). The net shows its highlight only while Shift is down, so a
    // pointer that moves across the canvas does not change the drawing.
    void setPointerNet(const QString &net, bool shift) {
        m_pointer_net = net;
        setShiftHeld(shift);
    }

    // The pointer is on a PIN: find the net through a wire that touches the
    // pin.
    void setPointerPin(const QString &pin_key, bool shift) {
        const QString base = baseKey(pin_key);
        for (auto *w : m_wires) {
            if (baseKey(w->sourceKey()) == base || baseKey(w->targetKey()) == base) {
                setPointerNet(w->netKey(), shift);
                return;
            }
        }
        setPointerNet(QString(), shift);
    }

    // Shift went down or up while the pointer stayed on the same item.
    void setShiftHeld(bool shift) { setHoveredNet(shift ? m_pointer_net : QString()); }

    // Keep the scene rect covering everything placed so far (plus working
    // margin) — the old fixed ±2000 rect made wide designs unreachable by
    // scrolling. Never shrinks below the default workspace.
    void updateSceneRect() {
        QRectF base(-2000, -2000, 4000, 4000);
        QRectF items = m_scene->itemsBoundingRect();
        if (!items.isNull())
            base = base.united(items.adjusted(-600, -600, 600, 600));
        if (m_scene->sceneRect() != base)
            m_scene->setSceneRect(base);
    }

    // Identity of a routed net by the pin/header items it connects (not pixel
    // positions — those collide under rounding). Collapsed bundle members share
    // the same header items, so they collapse to one key. Direction-agnostic
    // (all anchors pooled, then sorted) so a mixed-direction bundle still merges
    // into one bus instead of one per direction.
    static QString anchorKey(QVector<quintptr> anchors) {
        std::sort(anchors.begin(), anchors.end());
        QString k;
        for (quintptr a : anchors)
            k += QString::number(a) + QStringLiteral(";");
        return k;
    }

    void replanWires() {
        clearJunctionDots();

        // Recomputed below; reset so a freshly-expanded bundle splits back out.
        for (auto *w : m_wires)
            w->setVisible(true);

        QHash<QString, QVector<WireItem *>> by_src;
        for (auto *w : m_wires)
            by_src[baseKey(w->sourceKey())].push_back(w);

        QStringList src_keys = by_src.keys();
        std::sort(src_keys.begin(), src_keys.end());

        // Gather net endpoints in stable (sorted-key) order — lane
        // assignment in the router depends on allocation order.
        rust::Vec<FfiNet> nets;
        QVector<QVector<WireItem *>> net_wires; // parallel to nets
        QVector<QColor> net_colors;             // parallel to nets
        QHash<QString, int> net_index;          // anchor key -> index into nets
        QVector<WireItem *> hidden;             // collapsed-bundle duplicates
        for (const QString &src_key : src_keys) {
            Endpoint driver;
            if (!resolveEndpoint(src_key, driver))
                continue;
            FfiNet net;
            net.driver = FfiEndpoint{driver.pt.x(), driver.pt.y(), driver.exits_right, driver.col};
            QVector<WireItem *> wires;
            QVector<quintptr> anchors;
            anchors.push_back(reinterpret_cast<quintptr>(driver.anchor));
            bool all_anchored = driver.anchor != nullptr;
            for (auto *w : by_src[src_key]) {
                Endpoint l;
                if (!resolveEndpoint(w->targetKey(), l))
                    continue;
                net.loads.push_back(FfiEndpoint{l.pt.x(), l.pt.y(), l.exits_right, l.col});
                anchors.push_back(reinterpret_cast<quintptr>(l.anchor));
                all_anchored = all_anchored && l.anchor != nullptr;
                wires.push_back(w);
            }
            if (wires.isEmpty())
                continue;

            // A collapsed bundle's members resolve to the same header items, so
            // they share this key: keep one representative wire, hide the rest —
            // the result reads as a single wire. Unresolved anchors fall back to
            // a unique key so distinct nets never merge.
            QString key = all_anchored ? anchorKey(anchors) : src_key;
            if (net_index.contains(key)) {
                for (auto *w : wires)
                    hidden.push_back(w);
                continue;
            }
            net_index.insert(key, static_cast<int>(net_wires.size()));
            nets.push_back(std::move(net));
            net_wires.push_back(wires);
            // `wires` is not empty here. All wires of one source are on
            // one net.
            net_colors.push_back(WireItem::colorForNet(wires.first()->netKey()));
        }

        rust::Vec<FfiRect> obstacles;
        for (auto it = m_items.constBegin(); it != m_items.constEnd(); ++it) {
            QRectF r = it.value()->sceneBoundingRect();
            obstacles.push_back(FfiRect{r.left(), r.top(), r.right(), r.bottom()});
        }

        FfiRouteResult routes = plan_routes_ffi(
            std::move(nets), std::move(obstacles),
            FfiRouteParams{static_cast<double>(kColumnPitch), static_cast<double>(kWireLaneStep),
                           static_cast<double>(kWireStubMin)});

        size_t wi = 0;
        for (const auto &wires : net_wires) {
            for (auto *w : wires) {
                const FfiWire &fw = routes.wires[wi++];
                QVector<QPointF> pts;
                pts.reserve(static_cast<int>(fw.points.size()));
                for (const FfiPoint &fp : fw.points)
                    pts << QPointF(fp.x, fp.y);
                w->setWaypoints(pts);
            }
        }
        for (const FfiDot &d : routes.dots) {
            auto *dot = new JunctionDotItem(QPointF(d.x, d.y), net_colors[d.net],
                                            net_wires[d.net].first()->netKey());
            m_scene->addItem(dot);
            m_junction_dots.push_back(dot);
        }
        for (auto *w : hidden)
            w->setVisible(false);
        updateSceneRect();
    }

    void rebuildWires() {
        for (auto *w : m_wires) {
            m_scene->removeItem(w);
            delete w;
        }
        m_wires.clear();
        clearJunctionDots();
        m_hovered_net.clear();
        m_pointer_net.clear();

        int wc = m_state->wire_count();
        for (int i = 0; i < wc; ++i) {
            QString src_key = m_state->wire_source(i);
            QString dst_key = m_state->wire_target(i);
            auto *w = new WireItem(src_key, dst_key, m_state->wire_net(i));
            w->setAppState(m_state);
            w->setCanvasLayer(this);
            w->setWidth(m_state->wire_width(i));
            // Below instances (z=0) so the port polygons and module bodies draw
            // on top of the wire endpoints, not the other way around.
            w->setZValue(-1);
            m_scene->addItem(w);
            m_wires.push_back(w);
        }
        replanWires();
    }

    void onInstanceAdded(const QString &name) {
        int idx = find_instance_index(m_state, name);
        if (idx < 0)
            return;
        QString module = m_state->instance_module(idx);
        double x = m_state->instance_pos_x(idx);
        double y = m_state->instance_pos_y(idx);
        auto *item = new InstanceItem(m_state, name, module);
        item->setWireTool(&m_wire_tool);
        item->setCanvasLayer(this);
        m_scene->addItem(item);
        m_items.insert(name, item);
        item->setPos(x, y);
        rebuildTopPorts();
        rebuildWires();
    }

    void onInstanceRemoved(const QString &name) {
        auto it = m_items.find(name);
        if (it == m_items.end())
            return;
        m_scene->removeItem(it.value());
        delete it.value();
        m_items.erase(it);
        rebuildTopPorts();
        rebuildWires();
    }

    void onInstanceMoved(const QString &name, double x, double y) {
        auto it = m_items.find(name);
        if (it == m_items.end())
            return;
        if (it.value()->pos() != QPointF(x, y)) {
            it.value()->setPos(x, y);
        }
        rebuildTopPorts();
        replanWires();
        updateGroupHulls();
    }

    void onInstanceColumnChanged() {
        auto bounds = columnBounds();
        if (bounds != m_last_col_bounds) {
            m_last_col_bounds = bounds;
            rebuildTopPorts();
        }
        replanWires();
        updateGroupHulls();
    }

    // Per-entry change: only the named instance's pins can be affected
    // (pin layout depends on ports/bundles/generics, not on other
    // instances' port maps). Wires always rebuild — routing is global.
    void onPortMapChanged(const QString &inst_name) {
        if (auto *item = m_items.value(inst_name, nullptr))
            item->relayoutPins();
        rebuildWires();
    }

    // Bulk change (generic override, editor commit, undo of a batch):
    // anything may have moved, so relayout everything.
    void onPortMapChangedBulk() {
        for (auto it = m_items.begin(); it != m_items.end(); ++it) {
            it.value()->relayoutPins();
        }
        rebuildWires();
    }

    // Repaint every instance so selection borders track AppState's
    // selected_instance (InstanceItem::paint reads it directly).
    void refreshSelectionHighlight() {
        for (auto it = m_items.begin(); it != m_items.end(); ++it) {
            it.value()->update();
        }
    }

    InstanceItem *itemFor(const QString &name) const { return m_items.value(name, nullptr); }

  private:
    QGraphicsScene *m_scene;
    AppState *m_state;
    QHash<QString, InstanceItem *> m_items;
    std::vector<TopPortItem *> m_top_ports;
    QHash<QString, TopPortItem *> m_top_port_by_name;
    QHash<QString, QSet<QString>> m_open_bundles; // open port groups, by instance name
    std::vector<WireItem *> m_wires;
    std::vector<JunctionDotItem *> m_junction_dots;
    QVector<GroupHullItem *> m_group_hulls;
    std::pair<int, int> m_last_col_bounds = {0, 0};
    bool m_dragging = false; // a drag of blocks with the pointer is in progress
    QString m_hovered_net; // the net that shows the highlight
    QString m_pointer_net; // the net under the pointer, with or without Shift
    WireTool m_wire_tool;
};

} // namespace hdlc
