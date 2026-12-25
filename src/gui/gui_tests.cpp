// Tests of the C++ side of the GUI.
//
// The tests make the real main window and use it the way a user does: with
// mouse clicks and key presses from Qt Test, and through the actions of the
// menus. The application runs with the Qt `offscreen` platform. That
// platform draws into memory: no window shows on the screen, and the tests
// do not use the keyboard or the mouse of the user.
//
// Each test gets a new window and a new project in a temporary directory
// (`init`). The project has the modules `source` (output `q`) and `sink`
// (inputs `d` and `e`).

// Qt Test gives its helpers for widgets and for mouse and key events only
// when these two names are defined. The build systems of Qt define them for
// a target that links Qt Widgets; this build does not use one of those.
#define QT_GUI_LIB
#define QT_WIDGETS_LIB

#include "gui_tests.h"

#include "canvas.h"
#include "items.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDateTime>
#include <QDialog>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileSystemWatcher>
#include <QGraphicsView>
#include <QGuiApplication>
#include <QLineEdit>
#include <QLineF>
#include <QListView>
#include <QListWidget>
#include <QComboBox>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QTreeView>
#include <QScrollBar>
#include <QFileDevice>
#include <QPushButton>
#include <QFontMetrics>
#include <QPlainTextEdit>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <cmath>
#include <memory>

// Defined in app.cpp.
QMainWindow *hdlc_test_new_window();
void hdlc_test_open_project(QMainWindow *window, const QString &path);
void hdlc_test_keep_settings_in(const QString &dir);
void hdlc_test_apply_theme();
QStringList hdlc_test_editor_launch(const QString &command, const QString &terminal,
                                   const QString &source_path);

using namespace hdlc;

namespace {

// --- The window under test ---------------------------------------------------

struct Fixture {
    QTemporaryDir dir;
    std::unique_ptr<QMainWindow> window;
    AppState *state = nullptr;
    CanvasView *view = nullptr;
    QString project;

    QString file(const QString &name) const { return dir.filePath(name); }

    void writeModule(const QString &name, const QString &ports) const {
        QFile f(file(name + QStringLiteral(".vhd")));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(QStringLiteral("library ieee;\nuse ieee.std_logic_1164.all;\n\n"
                               "entity %1 is\n  port (%2);\nend entity;\n\n"
                               "architecture rtl of %1 is\nbegin\nend architecture;\n")
                    .arg(name, ports)
                    .toUtf8());
    }
};

std::unique_ptr<Fixture> g;

int pinCount(const InstanceItem *block) {
    int count = 0;
    for (QGraphicsItem *child : block->childItems())
        if (dynamic_cast<PortPinItem *>(child))
            ++count;
    return count;
}

QList<InstanceItem *> blocks() {
    QList<InstanceItem *> out;
    for (QGraphicsItem *item : g->view->scene()->items())
        if (auto *block = dynamic_cast<InstanceItem *>(item))
            out << block;
    return out;
}

int blocks_on_canvas() {
    return static_cast<int>(blocks().size());
}

InstanceItem *block(const QString &name) {
    for (InstanceItem *b : blocks())
        if (b->instanceName() == name)
            return b;
    return nullptr;
}

QList<WireItem *> wires() {
    QList<WireItem *> out;
    for (QGraphicsItem *item : g->view->scene()->items())
        if (auto *wire = dynamic_cast<WireItem *>(item))
            out << wire;
    return out;
}

WireItem *wireTo(const QString &target) {
    for (WireItem *w : wires())
        if (w->targetKey() == target)
            return w;
    return nullptr;
}

PortPinItem *pin(const QString &instance, const QString &port) {
    InstanceItem *b = block(instance);
    if (!b)
        return nullptr;
    for (QGraphicsItem *child : b->childItems())
        if (auto *p = dynamic_cast<PortPinItem *>(child); p && p->portName() == port)
            return p;
    return nullptr;
}

// The place of a scene point in the viewport of the canvas.
QPoint onCanvas(const QPointF &scene_pos) {
    return g->view->mapFromScene(scene_pos);
}

QPoint center(const QGraphicsItem *item) {
    return onCanvas(item->mapToScene(item->boundingRect().center()));
}

// The point of a pin that takes a click. The bounding rectangle of a pin
// goes across its block, so its center is not on the pin.
QPoint tip(const PortPinItem *pin) {
    return onCanvas(pin->tipScenePos());
}

// Move the pointer on the canvas with no button down. `QTest::mouseMove`
// is not used for this: with no button it calls `QCursor::setPos`, which
// sends no move event on the offscreen platform. The tests also must not
// use an interface that can move the pointer of the user.
void hover(const QPoint &pos, Qt::KeyboardModifiers modifiers = {}) {
    QWidget *viewport = g->view->viewport();
    QMouseEvent move(QEvent::MouseMove, pos, viewport->mapToGlobal(pos), Qt::NoButton, Qt::NoButton,
                     modifiers);
    QApplication::sendEvent(viewport, &move);
}

// The position of an instance in the model.
QPointF modelPos(const QString &name) {
    const int index = g->state->instance_index(name);
    return QPointF(g->state->instance_pos_x(index), g->state->instance_pos_y(index));
}

// The scene distance between two points of the viewport. A drag from `from`
// to `to` moves a block by this distance.
QPointF sceneDistance(const QPoint &from, const QPoint &to) {
    return g->view->mapToScene(to) - g->view->mapToScene(from);
}

bool near(const QPointF &a, const QPointF &b) {
    return std::abs(a.x() - b.x()) < 0.5 && std::abs(a.y() - b.y()) < 0.5;
}

// The center of the block is on a column of the grid.
bool onAColumn(const InstanceItem *block) {
    const qreal center = block->pos().x() + block->width() / 2.0;
    return std::abs(center - std::round(center / kColumnPitch) * kColumnPitch) < 1e-6;
}

// The route of the router: each part is horizontal or vertical. The line
// that a wire has during a drag is not, when its two pins are not level.
bool isARoute(const QVector<QPointF> &points) {
    for (int i = 1; i < points.size(); ++i)
        if (points[i].x() != points[i - 1].x() && points[i].y() != points[i - 1].y())
            return false;
    return points.size() >= 2;
}

// The number of junction dots that show.
int dotsThatShow() {
    int count = 0;
    for (QGraphicsItem *item : g->view->scene()->items())
        if (dynamic_cast<JunctionDotItem *>(item) && item->isVisible())
            ++count;
    return count;
}

// The scene point in the middle of the canvas view.
QPointF viewCenter() {
    return g->view->mapToScene(g->view->viewport()->rect().center());
}

// Press the left button at `from` and move the pointer to `to`. The button
// stays down.
void pressAndMove(const QPoint &from, const QPoint &to) {
    QTest::mousePress(g->view->viewport(), Qt::LeftButton, {}, from);
    QTest::mouseMove(g->view->viewport(), (from + to) / 2);
    QTest::mouseMove(g->view->viewport(), to);
}

QAction *action(const QString &text) {
    for (QAction *a : g->window->findChildren<QAction *>())
        if (a->text().remove(QLatin1Char('&')) == text)
            return a;
    return nullptr;
}

// The window refreshes some of its state from the event loop.
void settle() {
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
}

// A menu or a message box has an event loop of its own, and the call that
// opens it returns only when it closes. So the answer must come from a
// timer that runs in that loop. `answer` gets the open popup or dialog and
// returns true when it gave the answer. `*answered` counts the answers.
void answerNext(std::function<bool(QWidget *)> answer, int *answered) {
    auto *timer = new QTimer(qApp);
    auto ticks = std::make_shared<int>(0);
    QObject::connect(timer, &QTimer::timeout, timer, [timer, ticks, answer, answered]() {
        QWidget *open = QApplication::activePopupWidget();
        if (!open)
            open = QApplication::activeModalWidget();
        if (open && answer(open)) {
            ++*answered;
            timer->stop();
            timer->deleteLater();
        } else if (++*ticks > 300) {
            // No answer in 3 s: close what is open, so that the test fails
            // on its count of answers and does not stop the run.
            if (open)
                open->close();
            timer->stop();
            timer->deleteLater();
        }
    });
    timer->start(10);
}

// Trigger the entry `text` of the next menu that opens.
void chooseFromNextMenu(const QString &text, int *answered) {
    answerNext(
        [text](QWidget *open) {
            auto *menu = qobject_cast<QMenu *>(open);
            if (!menu)
                return false;
            for (QAction *a : menu->actions()) {
                if (a->text().remove(QLatin1Char('&')) == text) {
                    menu->setActiveAction(a);
                    QTest::keyClick(menu, Qt::Key_Return);
                    return true;
                }
            }
            return false;
        },
        answered);
}

// Trigger the entry `text` of the submenu `group` of the next menu that
// opens.
void chooseFromSubmenuOfNextMenu(const QString &group, const QString &text, int *answered) {
    answerNext(
        [group, text](QWidget *open) {
            auto *menu = qobject_cast<QMenu *>(open);
            if (!menu)
                return false;
            for (QAction *submenu : menu->actions()) {
                if (!submenu->menu() || submenu->text() != group)
                    continue;
                for (QAction *a : submenu->menu()->actions()) {
                    if (a->text() == text) {
                        a->trigger();
                        menu->close();
                        return true;
                    }
                }
            }
            return false;
        },
        answered);
}

// Click the button with the text `text` of the next message box that opens.
void clickTextInNextMessageBox(const QString &text, int *answered) {
    answerNext(
        [text](QWidget *open) {
            auto *box = qobject_cast<QMessageBox *>(open);
            if (!box)
                return false;
            for (QAbstractButton *b : box->buttons()) {
                if (b->text().remove(QLatin1Char('&')) == text) {
                    b->click();
                    return true;
                }
            }
            return false;
        },
        answered);
}

QByteArray content(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QString recoveryFile() {
    return g->file(QStringLiteral(".top.hdlc.autosave"));
}

// The window writes the recovery file 12 s after a change. The tests use
// a short time.
void useAShortAutosaveTime() {
    auto *timer = g->window->findChild<QTimer *>(QStringLiteral("autosave_timer"));
    QVERIFY(timer);
    QCOMPARE(timer->interval(), 12000);
    timer->setInterval(20);
}

// Click `button` of the next message box that opens.
void clickInNextMessageBox(QMessageBox::StandardButton button, int *answered) {
    answerNext(
        [button](QWidget *open) {
            auto *box = qobject_cast<QMessageBox *>(open);
            if (!box || !box->button(button))
                return false;
            box->button(button)->click();
            return true;
        },
        answered);
}

// What the dialogs of File > New did. A watcher answers each dialog that
// opens while it runs: it types `name` into a dialog with a text field,
// closes a message box and keeps its text, and counts and cancels a file
// dialog.
struct NewDialogs {
    int name_dialogs = 0;
    int file_dialogs = 0;
    QStringList messages;
};

NewDialogs newDesignFromTheMenu(const QString &name) {
    NewDialogs seen;
    QTimer watcher;
    QObject::connect(&watcher, &QTimer::timeout, &watcher, [&seen, name]() {
        QWidget *open = QApplication::activeModalWidget();
        if (auto *files = qobject_cast<QFileDialog *>(open)) {
            ++seen.file_dialogs;
            files->reject();
        } else if (auto *box = qobject_cast<QMessageBox *>(open)) {
            seen.messages << box->text();
            box->accept();
        } else if (auto *dialog = qobject_cast<QDialog *>(open)) {
            if (auto *edit = dialog->findChild<QLineEdit *>()) {
                edit->setText(name);
                ++seen.name_dialogs;
                dialog->accept();
            }
        }
    });
    watcher.start(10);
    // Returns when each dialog is closed.
    action(QStringLiteral("New..."))->trigger();
    watcher.stop();
    settle();
    return seen;
}

QListWidget *designsList() {
    return g->window->findChild<QListWidget *>(QStringLiteral("designs_list"));
}

// The names in the list of designs. The open design has the mark `*`.
QStringList designNames() {
    QStringList names;
    QListWidget *list = designsList();
    for (int i = 0; i < list->count(); ++i) {
        const QListWidgetItem *item = list->item(i);
        names << item->text() + (item->font().bold() ? QStringLiteral("*") : QString());
    }
    return names;
}

// Click the design with the file name `name` in the list of designs.
void clickDesign(const QString &name) {
    QListWidget *list = designsList();
    for (int i = 0; i < list->count(); ++i) {
        QListWidgetItem *item = list->item(i);
        if (QFileInfo(item->data(Qt::UserRole).toString()).completeBaseName() == name) {
            QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(item).center());
            return;
        }
    }
    QFAIL(qPrintable(QStringLiteral("no design %1 in the list").arg(name)));
}

QListView *libraryView() {
    return g->window->findChild<QListView *>(QStringLiteral("library_view"));
}

// The rows of the library list, as the user reads them.
QStringList libraryRows() {
    QStringList rows;
    const QAbstractItemModel *model = libraryView()->model();
    for (int i = 0; i < model->rowCount(); ++i)
        rows << model->index(i, 0).data(Qt::DisplayRole).toString();
    return rows;
}

} // namespace

// --- Each test ---------------------------------------------------------------

void GuiTests::init() {
    g = std::make_unique<Fixture>();
    QVERIFY(g->dir.isValid());
    g->writeModule(QStringLiteral("source"), QStringLiteral("q : out std_logic"));
    g->writeModule(QStringLiteral("sink"), QStringLiteral("d : in std_logic; e : in std_logic"));

    g->window.reset(hdlc_test_new_window());
    g->window->show();
    QVERIFY(QTest::qWaitForWindowExposed(g->window.get()));
    g->state = g->window->findChild<AppState *>();
    QVERIFY(g->state);
    for (QGraphicsView *v : g->window->findChildren<QGraphicsView *>())
        if (auto *canvas = dynamic_cast<CanvasView *>(v))
            g->view = canvas;
    QVERIFY(g->view);

    g->project = g->file(QStringLiteral("top.hdlc"));
    QVERIFY(g->state->new_project_at(g->project, 0));
    QVERIFY(g->state->add_library_path(g->file(QStringLiteral("source.vhd"))));
    QVERIFY(g->state->add_library_path(g->file(QStringLiteral("sink.vhd"))));
    QVERIFY(g->state->save_project());
    // Open it the way the operating system does. This makes the history
    // empty.
    hdlc_test_open_project(g->window.get(), g->project);
    settle();
    QVERIFY(!g->state->can_undo());
    QVERIFY(!g->state->getDirty());
}

void GuiTests::cleanup() {
    // To delete the window does not send a close event, so no dialog opens.
    g.reset();
}

void GuiTests::windowHasNoPresenceOnTheScreen() {
    QCOMPARE(QGuiApplication::platformName(), QStringLiteral("offscreen"));
    // Time for a look at the process from outside: the operating system
    // must not know it as an application with windows.
    if (qEnvironmentVariableIsSet("HDLC_GUI_TESTS_LINGER_MS"))
        QTest::qWait(qEnvironmentVariableIntValue("HDLC_GUI_TESTS_LINGER_MS"));
}

// `init` opened a design, and an open writes the list of recent designs.
// That write must go to the settings file of the tests. Before the
// correction it went to the settings of the user: the window made its
// QSettings with a constructor that ignores QSettings::setDefaultFormat.
void GuiTests::settingsOfTheWindowAreNotTheSettingsOfTheUser() {
    const QString key = QStringLiteral("recent_projects");
    const QString org = QStringLiteral("hdl-compose");
    // This only reads the settings of the user.
    const QSettings of_the_user(org, org);
    QVERIFY(!of_the_user.value(key).toStringList().contains(g->project));

    const QSettings of_the_tests(QSettings::IniFormat, QSettings::UserScope, org, org);
    QVERIFY(of_the_tests.value(key).toStringList().contains(g->project));
}

void GuiTests::clicksOnTwoPinsMakeAWire() {
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(640, 0)));
    PortPinItem *q = pin(QStringLiteral("source_0"), QStringLiteral("q"));
    PortPinItem *d = pin(QStringLiteral("sink_0"), QStringLiteral("d"));
    QVERIFY(q && d);
    QCOMPARE(g->state->wire_count(), 0);

    QTest::mouseClick(g->view->viewport(), Qt::LeftButton, {}, tip(q));
    QTest::mouseClick(g->view->viewport(), Qt::LeftButton, {}, tip(d));

    QCOMPARE(g->state->wire_count(), 1);
    QCOMPARE(g->state->port_map_entry(QStringLiteral("sink_0"), QStringLiteral("d")),
             QStringLiteral("source_0.q"));
    QVERIFY(wireTo(QStringLiteral("sink_0.d")));
}

// The handler of project_loaded puts the blocks on the grid. Before the
// correction that removed the redo history after each undo.
void GuiTests::undoAndRedoFromTheMenuGoThroughEachEdit() {
    QAction *undo = action(QStringLiteral("Undo"));
    QAction *redo = action(QStringLiteral("Redo"));
    QVERIFY(undo && redo);
    QVERIFY(!undo->isEnabled() && !redo->isEnabled());

    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(640, 0)));
    settle();
    QVERIFY(undo->isEnabled());
    QVERIFY(!redo->isEnabled());

    undo->trigger();
    settle();
    QCOMPARE(blocks().size(), 1);
    QVERIFY(redo->isEnabled());
    undo->trigger();
    settle();
    QCOMPARE(blocks().size(), 0);
    QVERIFY(!undo->isEnabled());

    redo->trigger();
    redo->trigger();
    settle();
    QCOMPARE(blocks().size(), 2);
    QCOMPARE(g->state->instance_count(), 2);
    QVERIFY(!redo->isEnabled());
}

void GuiTests::dragOfABlockIsOneUndoStep() {
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 400)));
    InstanceItem *b = block(QStringLiteral("source_1"));
    QVERIFY(b);
    const QPointF start = b->pos();
    const QPoint from = center(b);
    const QPoint to = onCanvas(b->mapToScene(b->boundingRect().center()) + QPointF(0, 300));

    QTest::mousePress(g->view->viewport(), Qt::LeftButton, {}, from);
    QTest::mouseMove(g->view->viewport(), (from + to) / 2);
    QTest::mouseMove(g->view->viewport(), to);
    QTest::mouseRelease(g->view->viewport(), Qt::LeftButton, {}, to);

    const int index = g->state->instance_index(QStringLiteral("source_1"));
    QVERIFY(g->state->instance_pos_y(index) > start.y() + 100);

    // One undo puts the block back. The next undo removes the block: the
    // drag made no second step.
    QVERIFY(g->state->undo());
    QCOMPARE(g->state->instance_pos_y(g->state->instance_index(QStringLiteral("source_1"))),
             start.y());
    QVERIFY(g->state->undo());
    QCOMPARE(g->state->instance_count(), 1);
}

// While the button is down, the block is where the pointer is, also between
// two columns. The other blocks, the other wires and the model do not
// change. The release puts the block on the nearest column, moves a block
// that is in its way, routes the wires and writes the model.
void GuiTests::dragMovesOnlyTheBlockAndTheReleasePlacesIt() {
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(640, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 400)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(640, 400)));
    QVERIFY(g->state->connect_pins(QStringLiteral("source_0.q"), QStringLiteral("sink_0.d")).committed);
    QVERIFY(g->state->connect_pins(QStringLiteral("source_0.q"), QStringLiteral("sink_0.e")).committed);
    QVERIFY(g->state->connect_pins(QStringLiteral("source_1.q"), QStringLiteral("sink_1.d")).committed);
    settle();
    // The net of `source_0.q` has two loads, so its route has a junction dot.
    QVERIFY(dotsThatShow() > 0);

    const QString name = QStringLiteral("source_0");
    InstanceItem *moved = block(name);
    InstanceItem *other = block(QStringLiteral("sink_0"));
    QVERIFY(moved && other);
    const QPointF start = moved->pos();
    const QPointF other_start = other->pos();
    const QVector<QPointF> other_route = wireTo(QStringLiteral("sink_1.d"))->waypoints();
    QVERIFY(onAColumn(moved));

    // Less than half a column to the right, and down.
    QPointF grab = moved->mapToScene(moved->boundingRect().center());
    QPoint from = onCanvas(grab);
    QPoint to = onCanvas(grab + QPointF(150, 30));
    QPointF by = sceneDistance(from, to);
    pressAndMove(from, to);

    QVERIFY(near(moved->pos(), start + by));
    QVERIFY(!onAColumn(moved));
    QCOMPARE(other->pos(), other_start);
    QCOMPARE(modelPos(name), start);
    QCOMPARE(wireTo(QStringLiteral("sink_1.d"))->waypoints(), other_route);
    // The wire of the block is one line from pin to pin.
    const QVector<QPointF> line = wireTo(QStringLiteral("sink_0.d"))->waypoints();
    QCOMPARE(line.size(), 2);
    QCOMPARE(line.first(), pin(name, QStringLiteral("q"))->tipScenePos());
    QCOMPARE(line.last(), pin(QStringLiteral("sink_0"), QStringLiteral("d"))->tipScenePos());
    QVERIFY(!isARoute(line));
    // The route of that net is gone, and its junction dot with it.
    QCOMPARE(dotsThatShow(), 0);

    QTest::mouseRelease(g->view->viewport(), Qt::LeftButton, {}, to);
    settle();

    // The nearest column is the column that the block came from.
    QCOMPARE(moved->pos().x(), start.x());
    QVERIFY(near(moved->pos(), start + QPointF(0, by.y())));
    QCOMPARE(modelPos(name), moved->pos());
    QVERIFY(isARoute(wireTo(QStringLiteral("sink_0.d"))->waypoints()));
    QVERIFY(dotsThatShow() > 0);

    // More than half a column to the right: the nearest column is the
    // column of `sink_0`, and the block is level with it.
    const QPointF second_start = moved->pos();
    grab = moved->mapToScene(moved->boundingRect().center());
    from = onCanvas(grab);
    to = onCanvas(grab + QPointF(400, 0));
    by = sceneDistance(from, to);
    pressAndMove(from, to);

    QVERIFY(near(moved->pos(), second_start + by));
    // No block makes room before the release.
    QCOMPARE(other->pos(), other_start);

    QTest::mouseRelease(g->view->viewport(), Qt::LeftButton, {}, to);
    settle();

    QCOMPARE(moved->pos().x() + moved->width() / 2.0, qreal(kColumnPitch));
    QCOMPARE(moved->pos().y(), second_start.y());
    // `sink_0` moved clear of the block, with the gap between two blocks.
    QVERIFY(other->pos() != other_start);
    const qreal moved_top = moved->pos().y(), moved_bottom = moved_top + moved->rect().height();
    const qreal other_top = other->pos().y(), other_bottom = other_top + other->rect().height();
    QVERIFY(std::max(other_top - moved_bottom, moved_top - other_bottom) >= kMinModuleVerticalGap - 1e-6);
    QCOMPARE(modelPos(name), moved->pos());
    QCOMPARE(modelPos(QStringLiteral("sink_0")), other->pos());
    QVERIFY(isARoute(wireTo(QStringLiteral("sink_0.d"))->waypoints()));
}

// A press that moves less than the click threshold is a click: it selects
// the block and does not move it.
void GuiTests::pressWithASmallMoveIsAClickAndLeavesTheBlockInItsPlace() {
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    settle();
    const QString name = QStringLiteral("source_0");
    InstanceItem *b = block(name);
    QVERIFY(b);
    const QPointF start = b->pos();
    const QPoint from = center(b);
    const QPoint to = from + QPoint(2, 2);
    QVERIFY(sceneDistance(from, to).manhattanLength() < kClickThresholdPx);
    QVERIFY(g->state->selected_instance().isEmpty());

    QTest::mousePress(g->view->viewport(), Qt::LeftButton, {}, from);
    QTest::mouseMove(g->view->viewport(), to);
    QTest::mouseRelease(g->view->viewport(), Qt::LeftButton, {}, to);
    settle();

    QCOMPARE(b->pos(), start);
    QCOMPARE(modelPos(name), start);
    QCOMPARE(g->state->selected_instance(), name);
}

// The row of a port group covers most of one side of its block, so a drag
// that starts on it moves the block. It moves the same way as a drag that
// starts on the body.
void GuiTests::dragOnTheRowOfAPortGroupMovesTheBlockWithThePointer() {
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(640, 0)));
    const QString name = QStringLiteral("sink_0");
    QVERIFY(g->state->create_manual_bundle(name, QStringLiteral("bus"), QStringLiteral("d,e")));
    settle();
    InstanceItem *b = block(name);
    QVERIFY(b);
    BundlePinItem *row = nullptr;
    for (QGraphicsItem *child : b->childItems())
        if (auto *r = dynamic_cast<BundlePinItem *>(child))
            row = r;
    QVERIFY(row);
    const QPointF start = b->pos();
    const QPointF grab = row->mapToScene(row->shape().boundingRect().center());
    const QPoint from = onCanvas(grab);
    const QPoint to = onCanvas(grab + QPointF(150, 30));
    const QPointF by = sceneDistance(from, to);
    QCOMPARE(g->view->itemAt(from), row);

    pressAndMove(from, to);
    QVERIFY(near(b->pos(), start + by));
    QVERIFY(!onAColumn(b));
    QCOMPARE(modelPos(name), start);

    QTest::mouseRelease(g->view->viewport(), Qt::LeftButton, {}, to);
    settle();
    b = block(name);
    QVERIFY(b);
    QCOMPARE(b->pos().x(), start.x());
    QVERIFY(near(b->pos(), start + QPointF(0, by.y())));
    QCOMPARE(modelPos(name), b->pos());
}

// A drag that starts on one block of a selection moves each selected block
// by the same distance, and the release places each of them.
void GuiTests::dragOfASelectionMovesEachSelectedBlockWithThePointer() {
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 400)));
    settle();
    InstanceItem *a = block(QStringLiteral("source_0"));
    InstanceItem *b = block(QStringLiteral("source_1"));
    QVERIFY(a && b);
    a->setSelected(true);
    b->setSelected(true);
    const QPointF a_start = a->pos();
    const QPointF b_start = b->pos();
    const QPointF grab = a->mapToScene(a->boundingRect().center());
    const QPoint from = onCanvas(grab);
    const QPoint to = onCanvas(grab + QPointF(150, 30));
    const QPointF by = sceneDistance(from, to);

    pressAndMove(from, to);
    QVERIFY(near(a->pos(), a_start + by));
    QVERIFY(near(b->pos(), b_start + by));

    QTest::mouseRelease(g->view->viewport(), Qt::LeftButton, {}, to);
    settle();
    QCOMPARE(a->pos().x(), a_start.x());
    QCOMPARE(b->pos().x(), b_start.x());
    QVERIFY(near(a->pos(), a_start + QPointF(0, by.y())));
    QVERIFY(near(b->pos(), b_start + QPointF(0, by.y())));
    QCOMPARE(modelPos(QStringLiteral("source_0")), a->pos());
    QCOMPARE(modelPos(QStringLiteral("source_1")), b->pos());
}

// Undo makes the canvas again from the model. The view must stay where it
// is, also when it shows a place outside the default work area. Before the
// correction, the canvas set its scene rectangle for a part of the blocks
// while it made them, and the view went back into the default work area.
void GuiTests::undoKeepsTheViewOfTheCanvas() {
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(640, 6000)));
    settle();
    InstanceItem *far = block(QStringLiteral("sink_0"));
    QVERIFY(far);
    const QPointF at = far->mapToScene(far->boundingRect().center());
    g->view->centerOn(at);
    const QPointF before = viewCenter();
    // The scroll bars have whole pixels, so the middle is near the block.
    QVERIFY(QLineF(before, at).length() < 3);

    QVERIFY(g->state->set_instance_locked(QStringLiteral("source_0"), true));
    QVERIFY(g->state->undo());
    settle();
    QCOMPARE(viewCenter(), before);
    QVERIFY(g->state->redo());
    settle();
    QCOMPARE(viewCenter(), before);
}

// A design that is larger than the view at the smallest zoom: Zoom to Fit
// puts its middle in the middle of the view. Before the correction, the
// last zoom step kept the point under the pointer in its place, so the
// result came from the position of the pointer.
void GuiTests::zoomToFitPutsTheDesignInTheMiddleWithThePointerOnTheCanvas() {
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(6400, 30000)));
    settle();
    const QPointF middle = g->view->scene()->itemsBoundingRect().center();
    QAction *fit = action(QStringLiteral("Zoom to Fit"));
    QVERIFY(fit);

    // The pointer is on the canvas, near a corner.
    g->view->setAttribute(Qt::WA_UnderMouse, true);
    hover(QPoint(20, 20));
    fit->trigger();
    settle();
    QCOMPARE(g->view->transform().m11(), kZoomMin);
    // One pixel of the view is 1 / kZoomMin of the scene.
    const QPointF off = viewCenter() - middle;
    QVERIFY2(std::abs(off.x()) < 2 / kZoomMin && std::abs(off.y()) < 2 / kZoomMin,
             qPrintable(QStringLiteral("the view is %1, %2 from the middle").arg(off.x()).arg(off.y())));
}

// The question about a recovery file comes after an open. The design is
// fitted into the view before the question, so that it shows behind it.
// Before the correction the fit came after the answer.
void GuiTests::questionAboutARecoveryFileShowsTheDesignBehindIt() {
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(6400, 6000)));
    QVERIFY(g->state->save_project());
    useAShortAutosaveTime();
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(7040, 6000)));
    QTRY_VERIFY(QFile::exists(recoveryFile()));
    g->window.reset();

    g->window.reset(hdlc_test_new_window());
    g->window->show();
    g->state = g->window->findChild<AppState *>();
    for (QGraphicsView *v : g->window->findChildren<QGraphicsView *>())
        if (auto *canvas = dynamic_cast<CanvasView *>(v))
            g->view = canvas;
    int answered = 0;
    bool design_in_view = false;
    answerNext(
        [&design_in_view](QWidget *open) {
            auto *box = qobject_cast<QMessageBox *>(open);
            if (!box)
                return false;
            InstanceItem *saved = block(QStringLiteral("source_0"));
            const QRectF shown = g->view->mapToScene(g->view->viewport()->rect()).boundingRect();
            design_in_view = saved && shown.contains(saved->sceneBoundingRect());
            for (QAbstractButton *b : box->buttons())
                if (b->text().remove(QLatin1Char('&')) == QStringLiteral("Discard"))
                    b->click();
            return true;
        },
        &answered);
    hdlc_test_open_project(g->window.get(), g->project);
    settle();

    QCOMPARE(answered, 1);
    QVERIFY(design_in_view);
    QCOMPARE(g->state->instance_count(), 1);
}

void GuiTests::deleteKeyRemovesTheSelectionAsOneUndoStep() {
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(640, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(640, 400)));
    QVERIFY(g->state->connect_pins(QStringLiteral("source_0.q"), QStringLiteral("sink_0.d")).committed);
    QVERIFY(g->state->connect_pins(QStringLiteral("source_0.q"), QStringLiteral("sink_0.e")).committed);
    QVERIFY(!g->state->promote_port_to_top(QStringLiteral("sink_1"), QStringLiteral("d")).isEmpty());
    settle();
    QCOMPARE(g->state->wire_count(), 3);
    QCOMPARE(g->state->top_port_count(), 1);

    // Two wires, the top-level port and one block.
    QVERIFY(wireTo(QStringLiteral("sink_0.d")) && wireTo(QStringLiteral("sink_0.e")));
    wireTo(QStringLiteral("sink_0.d"))->setSelected(true);
    wireTo(QStringLiteral("sink_0.e"))->setSelected(true);
    for (QGraphicsItem *item : g->view->scene()->items())
        if (dynamic_cast<TopPortItem *>(item))
            item->setSelected(true);
    block(QStringLiteral("sink_1"))->setSelected(true);
    QCOMPARE(g->view->scene()->selectedItems().size(), 4);

    g->view->setFocus();
    QTest::keyClick(g->view, Qt::Key_Delete);
    settle();
    QCOMPARE(g->state->wire_count(), 0);
    QCOMPARE(g->state->top_port_count(), 0);
    QCOMPARE(g->state->instance_count(), 2);

    QVERIFY(g->state->undo());
    settle();
    QCOMPARE(g->state->wire_count(), 3);
    QCOMPARE(g->state->top_port_count(), 1);
    QCOMPARE(g->state->instance_count(), 3);
    QCOMPARE(wires().size(), 3);
}

// To lock a block sends none of the signals that the window used for the
// Undo entry, so the entry stayed off.
void GuiTests::lockFromTheContextMenuTurnsTheUndoEntryOn() {
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QVERIFY(g->state->save_project());
    hdlc_test_open_project(g->window.get(), g->project);
    settle();
    QAction *undo = action(QStringLiteral("Undo"));
    QVERIFY(!undo->isEnabled());
    InstanceItem *b = block(QStringLiteral("source_0"));
    QVERIFY(b);
    QVERIFY(!g->state->instance_locked(QStringLiteral("source_0")));

    int chosen = 0;
    chooseFromNextMenu(QStringLiteral("Lock Position"), &chosen);
    const QPoint at = center(b);
    QContextMenuEvent event(QContextMenuEvent::Mouse, at, g->view->viewport()->mapToGlobal(at));
    QApplication::sendEvent(g->view->viewport(), &event);
    settle();

    QCOMPARE(chosen, 1);
    QVERIFY(g->state->instance_locked(QStringLiteral("source_0")));
    QVERIFY(undo->isEnabled());
}

// A file can reference a load, so the pin that a wire references does not
// give its net. The canvas showed such a net in two colors.
void GuiTests::wiresOfOneNetHaveOneColorAndOneHighlight() {
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(640, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(1280, 0)));
    // One net as a chain, and a second net with no driver.
    QVERIFY(g->state->set_port_map_entry(QStringLiteral("sink_0"), QStringLiteral("d"),
                                         QStringLiteral("source_0.q")));
    QVERIFY(g->state->set_port_map_entry(QStringLiteral("sink_1"), QStringLiteral("d"),
                                         QStringLiteral("sink_0.d")));
    QVERIFY(g->state->set_port_map_entry(QStringLiteral("sink_1"), QStringLiteral("e"),
                                         QStringLiteral("sink_0.e")));
    settle();
    WireItem *first = wireTo(QStringLiteral("sink_0.d"));
    WireItem *second = wireTo(QStringLiteral("sink_1.d"));
    WireItem *other = wireTo(QStringLiteral("sink_1.e"));
    QVERIFY(first && second && other);

    QCOMPARE(first->netKey(), second->netKey());
    QVERIFY(first->netKey() != other->netKey());
    QCOMPARE(first->pen().color(), second->pen().color());

    // Shift and the pointer on a pin of the net: each wire of the net
    // shows the highlight, and the wire of the other net fades.
    const qreal normal = first->pen().widthF();
    PortPinItem *p = pin(QStringLiteral("sink_1"), QStringLiteral("d"));
    QVERIFY(p);
    g->view->zoomToFit();
    hover(tip(p) + QPoint(0, 60));
    hover(tip(p), Qt::ShiftModifier);
    QVERIFY(first->pen().widthF() > normal);
    QVERIFY(second->pen().widthF() > normal);
    QCOMPARE(other->pen().widthF(), normal);
    QVERIFY(other->pen().color().alpha() < 255);

    // The pointer leaves the pin: no highlight stays.
    hover(tip(p) + QPoint(0, 200), Qt::ShiftModifier);
    QCOMPARE(first->pen().widthF(), normal);
    QCOMPARE(other->pen().color().alpha(), 255);
}

// --- A source that changes on the disk ---------------------------------------

// The file watcher normally reports a changed source, and the reload
// builds the canvas again. When the watcher misses the change, the next
// edit brings the new module in. The canvas then kept the old pins.
void GuiTests::changedSourceThatComesInWithAnEditShowsItsNewPins() {
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(0, 0)));
    QCOMPARE(pinCount(block(QStringLiteral("sink_0"))), 2);

    // The watcher is off for this change.
    auto *watcher = g->window->findChild<QFileSystemWatcher *>();
    QVERIFY(watcher);
    watcher->removePaths(watcher->files());
    g->writeModule(QStringLiteral("sink"),
                   QStringLiteral("d : in std_logic; e : in std_logic; f : in std_logic"));
    {
        // The library cache compares modification times.
        QFile f(g->file(QStringLiteral("sink.vhd")));
        QVERIFY(f.open(QIODevice::ReadWrite));
        QVERIFY(f.setFileTime(QDateTime::currentDateTime().addSecs(5), QFileDevice::FileModificationTime));
    }

    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(640, 0)));
    settle();

    QCOMPARE(blocks_on_canvas(), 2);
    QCOMPARE(pinCount(block(QStringLiteral("sink_0"))), 3);
    // The rebuild is not an edit: the history has the two blocks only.
    QVERIFY(g->state->undo());
    QVERIFY(g->state->undo());
    QCOMPARE(g->state->instance_count(), 0);
    QVERIFY(!g->state->can_undo());
}

// --- Recovery file -----------------------------------------------------------

void GuiTests::autosaveWritesTheRecoveryFileAndSaveRemovesIt() {
    useAShortAutosaveTime();
    const QByteArray saved = content(g->project);
    QVERIFY(!QFile::exists(recoveryFile()));

    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QTRY_VERIFY(QFile::exists(recoveryFile()));
    QVERIFY(content(recoveryFile()).contains("source_0"));
    // Only a save of the user changes the project file.
    QCOMPARE(content(g->project), saved);
    QVERIFY(g->state->getDirty());

    // File > Save.
    action(QStringLiteral("Save"))->trigger();
    QVERIFY(!g->state->getDirty());
    QVERIFY(!QFile::exists(recoveryFile()));
    QVERIFY(content(g->project).contains("source_0"));
    // No change after the save: the timer writes no new file.
    QTest::qWait(100);
    QVERIFY(!QFile::exists(recoveryFile()));
}

// Cmd+S on macOS, Ctrl+S elsewhere: Qt gives the two the same name.
void GuiTests::saveKeySavesTheProject() {
    useAShortAutosaveTime();
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QTRY_VERIFY(QFile::exists(recoveryFile()));
    QVERIFY(g->state->getDirty());

    g->window->activateWindow();
    g->view->setFocus();
    QTest::keyClick(g->view, Qt::Key_S, Qt::ControlModifier);

    QVERIFY(!g->state->getDirty());
    QVERIFY(content(g->project).contains("source_0"));
    QVERIFY(!QFile::exists(recoveryFile()));
}

void GuiTests::closeAsksAndDiscardRemovesTheRecoveryFile() {
    useAShortAutosaveTime();
    const QByteArray saved = content(g->project);
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QTRY_VERIFY(QFile::exists(recoveryFile()));

    // Cancel: the window stays, and the changes and the file stay.
    int answered = 0;
    clickInNextMessageBox(QMessageBox::Cancel, &answered);
    QVERIFY(!g->window->close());
    QCOMPARE(answered, 1);
    QVERIFY(g->window->isVisible());
    QVERIFY(QFile::exists(recoveryFile()));

    // Discard: the window closes with no save, and the file goes away.
    clickInNextMessageBox(QMessageBox::Discard, &answered);
    QVERIFY(g->window->close());
    QCOMPARE(answered, 2);
    QVERIFY(!g->window->isVisible());
    QVERIFY(!QFile::exists(recoveryFile()));
    QCOMPARE(content(g->project), saved);
}

void GuiTests::closeWithSaveWritesTheProject() {
    useAShortAutosaveTime();
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QTRY_VERIFY(QFile::exists(recoveryFile()));

    int answered = 0;
    clickInNextMessageBox(QMessageBox::Save, &answered);
    QVERIFY(g->window->close());
    QCOMPARE(answered, 1);
    QVERIFY(content(g->project).contains("source_0"));
    QVERIFY(!QFile::exists(recoveryFile()));
}

void GuiTests::openAfterAStopOffersTheChanges_data() {
    QTest::addColumn<QString>("button");
    QTest::addColumn<int>("blocks");
    QTest::addColumn<bool>("file_stays");
    QTest::newRow("recover") << QStringLiteral("Recover") << 1 << true;
    QTest::newRow("discard") << QStringLiteral("Discard") << 0 << false;
}

void GuiTests::openAfterAStopOffersTheChanges() {
    QFETCH(QString, button);
    QFETCH(int, blocks);
    QFETCH(bool, file_stays);

    useAShortAutosaveTime();
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QTRY_VERIFY(QFile::exists(recoveryFile()));
    // The program stops: the window goes away with no close event, as it
    // does when the process ends.
    g->window.reset();

    g->window.reset(hdlc_test_new_window());
    g->window->show();
    g->state = g->window->findChild<AppState *>();
    for (QGraphicsView *v : g->window->findChildren<QGraphicsView *>())
        if (auto *canvas = dynamic_cast<CanvasView *>(v))
            g->view = canvas;
    int answered = 0;
    clickTextInNextMessageBox(button, &answered);
    hdlc_test_open_project(g->window.get(), g->project);
    settle();

    QCOMPARE(answered, 1);
    QCOMPARE(g->state->instance_count(), blocks);
    QCOMPARE(blocks_on_canvas(), blocks);
    // Recovered changes are not saved yet; with Discard the project is as
    // the file has it.
    QCOMPARE(g->state->getDirty(), blocks > 0);
    QCOMPARE(QFile::exists(recoveryFile()), file_stays);
}

// --- Entry point -------------------------------------------------------------

// File > New with a design open asks for a name and a language only. The
// new design goes into the folder of the open design, where the two can use
// each other. Before, a file dialog asked for the place.
void GuiTests::newDesignGoesIntoTheFolderOfTheOpenDesignWithNoFileDialog() {
    NewDialogs seen = newDesignFromTheMenu(QStringLiteral("child"));
    QCOMPARE(seen.name_dialogs, 1);
    QCOMPARE(seen.file_dialogs, 0);
    QCOMPARE(seen.messages, QStringList());
    QVERIFY(QFile::exists(g->file(QStringLiteral("child.hdlc"))));
    QCOMPARE(QFileInfo(g->state->current_project_path()).fileName(), QStringLiteral("child.hdlc"));
    QCOMPARE(g->state->getProject_name(), QStringLiteral("child"));
    QCOMPARE(g->state->project_language(), 0);

    // The name of a design of the folder is refused, and the open design
    // stays.
    seen = newDesignFromTheMenu(QStringLiteral("top"));
    QCOMPARE(seen.file_dialogs, 0);
    QCOMPARE(seen.messages.size(), 1);
    QVERIFY2(seen.messages.first().contains(QStringLiteral("is there already")),
             qPrintable(seen.messages.first()));
    QCOMPARE(g->state->getProject_name(), QStringLiteral("child"));
}

// The sidebar lists the designs of the folder. A click on one opens it,
// with the question about changes that are not saved.
void GuiTests::clickInTheListOfDesignsOpensThatDesign() {
    // No design has generated HDL: each one has that note.
    const QString top = QStringLiteral("top (not generated)");
    const QString child = QStringLiteral("child (not generated)");
    QCOMPARE(designNames(), QStringList{top + QLatin1Char('*')});
    NewDialogs seen = newDesignFromTheMenu(QStringLiteral("child"));
    QCOMPARE(seen.messages, QStringList());
    QCOMPARE(designNames(), (QStringList{child + QLatin1Char('*'), top}));

    clickDesign(QStringLiteral("top"));
    QTRY_COMPARE(g->state->getProject_name(), QStringLiteral("top"));
    QTRY_COMPARE(designNames(), (QStringList{child, top + QLatin1Char('*')}));

    // A click on the open design does nothing.
    clickDesign(QStringLiteral("top"));
    settle();
    QCOMPARE(g->state->getProject_name(), QStringLiteral("top"));

    // With a change that is not saved, the switch asks. Cancel stays.
    QVERIFY(g->state->add_instance(QStringLiteral("u_a"), QStringLiteral("source")));
    int answered = 0;
    clickInNextMessageBox(QMessageBox::Cancel, &answered);
    clickDesign(QStringLiteral("child"));
    QTRY_COMPARE(answered, 1);
    settle();
    QCOMPARE(g->state->getProject_name(), QStringLiteral("top"));
    QVERIFY(g->state->getDirty());

    // Discard opens the other design.
    clickInNextMessageBox(QMessageBox::Discard, &answered);
    clickDesign(QStringLiteral("child"));
    QTRY_COMPARE(answered, 2);
    QTRY_COMPARE(g->state->getProject_name(), QStringLiteral("child"));
    QVERIFY(!g->state->getDirty());
    QTRY_COMPARE(designNames(), (QStringList{child + QLatin1Char('*'), top}));
}

// Generate makes the open design a module of the folder. A new design
// then has it in its library list with the mark "(design)", and a double
// click places it: the block has the top-level ports of the child, and the
// files of the child are in the library. One undo removes the two.
void GuiTests::generatedDesignIsInTheLibraryOfANewDesignAndADoubleClickPlacesIt() {
    QVERIFY(g->state->add_instance(QStringLiteral("u_a"), QStringLiteral("source")));
    g->state->promote_port_to_top(QStringLiteral("u_a"), QStringLiteral("q"));
    QVERIFY(g->state->save_project());
    QCOMPARE(designNames(), QStringList{QStringLiteral("top (not generated)*")});
    action(QStringLiteral("Generate HDL"))->trigger();
    QVERIFY(QFile::exists(g->file(QStringLiteral("top.vhd"))));
    QTRY_COMPARE(designNames(), QStringList{QStringLiteral("top*")});
    // A design is not a module for itself.
    QCOMPARE(libraryRows(), (QStringList{QStringLiteral("source"), QStringLiteral("sink")}));

    NewDialogs seen = newDesignFromTheMenu(QStringLiteral("parent"));
    QCOMPARE(seen.messages, QStringList());
    QTRY_COMPARE(designNames(),
                 (QStringList{QStringLiteral("parent (not generated)*"), QStringLiteral("top")}));
    QCOMPARE(libraryRows(), QStringList{QStringLiteral("top (design)")});
    QCOMPARE(g->state->library_path_count(), 0);

    QListView *library = libraryView();
    QTest::mouseDClick(library->viewport(), Qt::LeftButton, {},
                       library->visualRect(library->model()->index(0, 0)).center());
    settle();
    QCOMPARE(blocks_on_canvas(), 1);
    QCOMPARE(pinCount(blocks().first()), 1);
    QCOMPARE(g->state->library_path_count(), 3);
    QCOMPARE(libraryRows(), (QStringList{QStringLiteral("top (design)"), QStringLiteral("source"),
                                         QStringLiteral("sink")}));

    action(QStringLiteral("Undo"))->trigger();
    settle();
    QCOMPARE(blocks_on_canvas(), 0);
    QCOMPARE(g->state->library_path_count(), 0);
    QCOMPARE(libraryRows(), QStringList{QStringLiteral("top (design)")});
    QVERIFY(!g->state->can_undo());
}

// A drag of a module from the library list ends with a drop on the canvas.
// The offscreen platform has no drag session, so the test sends the events
// of the drop itself. The data is the data that `LibraryView::startDrag`
// gives: the module name of the row. The block lands in the column of the
// pointer, and the drop is one undo step.
void GuiTests::dropOfAModuleFromTheLibraryPlacesABlockInTheColumnOfThePointer() {
    QCOMPARE(libraryRows(), (QStringList{QStringLiteral("source"), QStringLiteral("sink")}));
    const QModelIndex row = libraryView()->model()->index(1, 0);
    QMimeData module;
    module.setData(QString::fromLatin1(kModuleMimeType), row.data(Qt::UserRole).toString().toUtf8());
    QWidget *viewport = g->view->viewport();
    const QPoint at = viewport->rect().center();
    const qreal column = std::round(g->view->mapToScene(at).x() / kColumnPitch);

    // The canvas refuses data that is not a module.
    QMimeData text;
    text.setText(QStringLiteral("sink"));
    QDragEnterEvent refused(QPointF(at), Qt::CopyAction, &text, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(viewport, &refused);
    QVERIFY(!refused.isAccepted());
    QDropEvent no_drop(QPointF(at), Qt::CopyAction, &text, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(viewport, &no_drop);
    QCOMPARE(blocks_on_canvas(), 0);

    QDragEnterEvent enter(QPointF(at), Qt::CopyAction, &module, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(viewport, &enter);
    QVERIFY(enter.isAccepted());
    QDragMoveEvent move(QPointF(at), Qt::CopyAction, &module, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(viewport, &move);
    QVERIFY(move.isAccepted());
    QDropEvent drop(QPointF(at), Qt::CopyAction, &module, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(viewport, &drop);
    QVERIFY(drop.isAccepted());
    settle();

    QCOMPARE(blocks_on_canvas(), 1);
    QCOMPARE(g->state->instance_name(0), QStringLiteral("sink_0"));
    InstanceItem *block = blocks().first();
    QCOMPARE(block->pos().x() + block->width() / 2.0, column * kColumnPitch);

    action(QStringLiteral("Undo"))->trigger();
    settle();
    QCOMPARE(blocks_on_canvas(), 0);
    QVERIFY(!g->state->can_undo());
}

// The menu "Logic" of the menu bar has the built-in gates in two groups. An
// entry places its gate as a block. The name of the block has no `$`, and
// an input with no connection is an error. The library list has no gate.
void GuiTests::logicMenuPlacesAGate() {
    QHash<QString, QStringList> entries;
    QAction *not_gate = nullptr;
    for (QMenu *menu : g->window->findChildren<QMenu *>()) {
        for (QAction *a : menu->actions()) {
            entries[menu->title()] << a->text();
            if (menu->title() == QStringLiteral("Basic Logic") && a->text() == QStringLiteral("NOT"))
                not_gate = a;
        }
    }
    const QStringList gates{QStringLiteral("AND"),  QStringLiteral("OR"),  QStringLiteral("XOR"),
                            QStringLiteral("NOT"),  QStringLiteral("NAND"), QStringLiteral("NOR"),
                            QStringLiteral("XNOR")};
    QCOMPARE(entries.value(QStringLiteral("Basic Logic")), gates);
    QCOMPARE(entries.value(QStringLiteral("Vector Logic")), gates);
    QCOMPARE(libraryRows(), (QStringList{QStringLiteral("source"), QStringLiteral("sink")}));

    QVERIFY(not_gate);
    not_gate->trigger();
    settle();
    QCOMPARE(blocks_on_canvas(), 1);
    QCOMPARE(g->state->instance_name(0), QStringLiteral("not_0"));
    QCOMPARE(g->state->instance_module(0), QStringLiteral("$not"));
    // The block shows the operation, not the module name.
    QCOMPARE(blocks().first()->moduleLabel(), QStringLiteral("NOT"));
    QCOMPARE(pinCount(blocks().first()), 2);
    QCOMPARE(g->state->validation_error_count(), 1);

    action(QStringLiteral("Undo"))->trigger();
    settle();
    QCOMPARE(blocks_on_canvas(), 0);
}

// A right click on the empty canvas opens the menu of the gates, and the
// gate goes into the column of the pointer.
void GuiTests::rightClickOnTheEmptyCanvasPlacesAGateAtThePointer() {
    const QPoint at = g->view->viewport()->rect().center();
    const qreal column = std::round(g->view->mapToScene(at).x() / kColumnPitch);

    int chosen = 0;
    chooseFromSubmenuOfNextMenu(QStringLiteral("Vector Logic"), QStringLiteral("XOR"), &chosen);
    QContextMenuEvent event(QContextMenuEvent::Mouse, at, g->view->viewport()->mapToGlobal(at));
    QApplication::sendEvent(g->view->viewport(), &event);
    settle();

    QCOMPARE(chosen, 1);
    QCOMPARE(blocks_on_canvas(), 1);
    QCOMPARE(g->state->instance_name(0), QStringLiteral("xor_vec_0"));
    QCOMPARE(g->state->instance_module(0), QStringLiteral("$xor_vec"));
    InstanceItem *block = blocks().first();
    QCOMPARE(block->moduleLabel(), QStringLiteral("XOR (vector)"));
    QCOMPARE(block->pos().x() + block->width() / 2.0, column * kColumnPitch);
}

// The block of a gate shows the image of its operation, in the light color
// of the text of a block. The images of two operations are different, a
// vector gate has the image of its scalar gate, and a module of the library
// has no image.
void GuiTests::eachGateHasASymbolOfItsOwn() {
    QList<QImage> symbols;
    for (int i = 0; i < g->state->gate_count(); ++i) {
        const QString module = g->state->gate_name(i);
        const QImage symbol = gate_symbol(module);
        QVERIFY2(!symbol.isNull(), qPrintable(module));
        if (g->state->gate_is_vector(i)) {
            QCOMPARE(symbol, gate_symbol(module.chopped(4)));
            continue;
        }
        QVERIFY2(!symbols.contains(symbol), qPrintable(module));
        symbols << symbol;
        // Each pixel of a line has the color, and the ground is clear.
        int lines = 0;
        for (int y = 0; y < symbol.height(); ++y) {
            for (int x = 0; x < symbol.width(); ++x) {
                const QColor pixel = symbol.pixelColor(x, y);
                if (pixel.alpha() == 255) {
                    QCOMPARE(pixel.rgb(), kGateSymbolColor.rgb());
                    ++lines;
                }
            }
        }
        QVERIFY2(lines > 300, qPrintable(module));
        QCOMPARE(symbol.pixelColor(2, 2).alpha(), 0);
    }
    QCOMPARE(symbols.size(), 7);
    QVERIFY(gate_symbol(QStringLiteral("source")).isNull());
}

// A module lost a port while the design was closed. The connection to that
// port stays in the file, and the block has no pin for it. The context menu
// of the block removes it, as one undo step.
void GuiTests::contextMenuRemovesAConnectionToAPortThatIsGone() {
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(640, 0)));
    QVERIFY(g->state->set_port_map_entry(QStringLiteral("sink_0"), QStringLiteral("d"),
                                         QStringLiteral("source_0.q")));
    QVERIFY(g->state->save_project());
    QCOMPARE(g->state->validation_error_count(), 0);

    // The source changes with the design closed: `q` has the name `q2`.
    auto *watcher = g->window->findChild<QFileSystemWatcher *>();
    QVERIFY(watcher);
    watcher->removePaths(watcher->files());
    g->writeModule(QStringLiteral("source"), QStringLiteral("q2 : out std_logic"));
    hdlc_test_open_project(g->window.get(), g->project);
    settle();
    QVERIFY(g->state->validation_error_count() > 0);
    QCOMPARE(g->state->stale_connection_count(QStringLiteral("source_0")), 1);
    QVERIFY(!g->state->can_undo());

    int chosen = 0;
    chooseFromNextMenu(QStringLiteral("Remove Stale Connections (1)"), &chosen);
    const QPoint at = center(block(QStringLiteral("source_0")));
    QContextMenuEvent event(QContextMenuEvent::Mouse, at, g->view->viewport()->mapToGlobal(at));
    QApplication::sendEvent(g->view->viewport(), &event);
    QTRY_COMPARE(g->state->stale_connection_count(QStringLiteral("source_0")), 0);

    QCOMPARE(chosen, 1);
    QCOMPARE(g->state->validation_error_count(), 0);
    QCOMPARE(g->state->port_map_entry(QStringLiteral("sink_0"), QStringLiteral("d")), QString());
    QTRY_VERIFY(action(QStringLiteral("Undo"))->isEnabled());

    // A block with no stale connection has no such entry.
    int other = 0;
    chooseFromNextMenu(QStringLiteral("Lock Position"), &other);
    QContextMenuEvent again(QContextMenuEvent::Mouse, at, g->view->viewport()->mapToGlobal(at));
    QApplication::sendEvent(g->view->viewport(), &again);
    QCOMPARE(other, 1);
}

// Goto Source starts the editor command of the settings. The terminal is a
// setting of its own: with no terminal the command runs alone, with the
// command of a terminal it is the argument of that command, and iTerm2 and
// Terminal (macOS) get it as text through AppleScript. The path is one word
// for the shell in each case.
void GuiTests::editorCommandRunsInTheTerminalOfTheSettings() {
    const QString path = QStringLiteral("/tmp/a dir/it's.vhd");
    const QString quoted = QStringLiteral("'/tmp/a dir/it'\\''s.vhd'");
    QString shell = qEnvironmentVariable("SHELL");
    if (shell.isEmpty())
        shell = QStringLiteral("/bin/sh");
    const QStringList in_shell{shell, QStringLiteral("-l"), QStringLiteral("-c")};

    QCOMPARE(hdlc_test_editor_launch(QStringLiteral("zed {file}"), QString(), path),
             in_shell + QStringList{QStringLiteral("zed ") + quoted});
    // The path goes to the end of a command with no {file}.
    QCOMPARE(hdlc_test_editor_launch(QStringLiteral("nvim"), QStringLiteral("kitty -e"), path),
             in_shell + QStringList{QStringLiteral("kitty -e nvim ") + quoted});

#ifdef Q_OS_MACOS
    const QStringList iterm =
        hdlc_test_editor_launch(QStringLiteral("nvim {file}"), QStringLiteral("iTerm2"), path);
    QCOMPARE(iterm.size(), 4);
    QCOMPARE(iterm.at(0), QStringLiteral("/usr/bin/osascript"));
    QCOMPARE(iterm.at(1), QStringLiteral("-e"));
    QVERIFY(iterm.at(2).contains(QStringLiteral("tell application \"iTerm\"")));
    QVERIFY(iterm.at(2).contains(QStringLiteral("write text (item 1 of argv)")));
    // The window of the terminal closes when the editor ends with no error.
    QCOMPARE(iterm.at(3), QStringLiteral("nvim ") + quoted + QStringLiteral(" && exit"));

    const QStringList terminal =
        hdlc_test_editor_launch(QStringLiteral("nvim {file}"), QStringLiteral("Terminal"), path);
    QCOMPARE(terminal.size(), 4);
    QVERIFY(terminal.at(2).contains(QStringLiteral("tell application \"Terminal\"")));
    QVERIFY(terminal.at(2).contains(QStringLiteral("do script (item 1 of argv)")));
    QCOMPARE(terminal.at(3), iterm.at(3));
#endif
}

// The Preferences dialog has one field for the editor command and one for
// the terminal, and stores each in a key of its own.
void GuiTests::preferencesKeepTheTerminalApartFromTheEditorCommand() {
    QAction *preferences = nullptr;
    for (QAction *a : g->window->findChildren<QAction *>()) {
        if (a->text().remove(QLatin1Char('&')) == QStringLiteral("Preferences..."))
            preferences = a;
    }
    QVERIFY(preferences);

    int answered = 0;
    answerNext(
        [](QWidget *open) {
            auto *command = open->findChild<QLineEdit *>(QStringLiteral("editor_command_edit"));
            auto *terminal = open->findChild<QComboBox *>(QStringLiteral("editor_terminal_combo"));
            auto *dialog = qobject_cast<QDialog *>(open);
            if (!command || !terminal || !dialog)
                return false;
            command->setText(QStringLiteral("nvim {file}"));
            terminal->setCurrentText(QStringLiteral("kitty -e"));
            dialog->accept();
            return true;
        },
        &answered);
    preferences->trigger();
    QCOMPARE(answered, 1);

    const QString org = QStringLiteral("hdl-compose");
    {
        const QSettings stored(QSettings::IniFormat, QSettings::UserScope, org, org);
        QCOMPARE(stored.value(QStringLiteral("editor_command")).toString(), QStringLiteral("nvim {file}"));
        QCOMPARE(stored.value(QStringLiteral("editor_terminal")).toString(), QStringLiteral("kitty -e"));
    }

    // The dialog shows the stored values the next time.
    answerNext(
        [](QWidget *open) {
            auto *command = open->findChild<QLineEdit *>(QStringLiteral("editor_command_edit"));
            auto *terminal = open->findChild<QComboBox *>(QStringLiteral("editor_terminal_combo"));
            auto *dialog = qobject_cast<QDialog *>(open);
            if (!command || !terminal || !dialog)
                return false;
            if (command->text() != QStringLiteral("nvim {file}") ||
                terminal->currentText() != QStringLiteral("kitty -e"))
                return false;
            dialog->reject();
            return true;
        },
        &answered);
    preferences->trigger();
    QCOMPARE(answered, 2);
}

// --- Text of the editor that is not committed --------------------------------

// The text editor of the open instance.
static QPlainTextEdit *miniEditor() {
    return g->window->findChild<QPlainTextEdit *>();
}

// Select `sink_0` and type a port map with `d => rhs`.
static void typeThePortMapOfTheSink(const QString &rhs) {
    g->state->set_selected_instance(QStringLiteral("sink_0"));
    miniEditor()->setPlainText(
        QStringLiteral("port map (\n    d => %1,\n    e => open\n);\n").arg(rhs));
}

// Save, close and Undo start with a key or from the menu bar, so the editor
// keeps the focus and sends no commit. They used the design without the
// text, and the text was lost.
void GuiTests::typedTextIsInTheDesignForSaveCloseAndUndo() {
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(640, 0)));
    const auto connection = []() {
        return g->state->port_map_entry(QStringLiteral("sink_0"), QStringLiteral("d"));
    };

    typeThePortMapOfTheSink(QStringLiteral("source_0.q"));
    QCOMPARE(connection(), QString());
    action(QStringLiteral("Save"))->trigger();
    QCOMPARE(connection(), QStringLiteral("source_0.q"));
    QVERIFY(content(g->project).contains("InstancePort"));

    // Undo takes back the typed text, and no later commit brings it again.
    typeThePortMapOfTheSink(QStringLiteral("'1'"));
    settle();
    action(QStringLiteral("Undo"))->setEnabled(true);
    action(QStringLiteral("Undo"))->trigger();
    settle();
    QCOMPARE(connection(), QStringLiteral("source_0.q"));
    // The editor stays on its instance and shows the design.
    QVERIFY(miniEditor()->toPlainText().contains(QStringLiteral("source_0.q")));
    action(QStringLiteral("Save"))->trigger();
    QCOMPARE(connection(), QStringLiteral("source_0.q"));
    QVERIFY(!g->state->getDirty());

    typeThePortMapOfTheSink(QStringLiteral("'0'"));
    QVERIFY(!g->state->getDirty());
    int answered = 0;
    clickInNextMessageBox(QMessageBox::Save, &answered);
    QVERIFY(g->window->close());
    QCOMPARE(answered, 1);
    QVERIFY(content(g->project).contains("'0'"));
}

void GuiTests::saveAsksAboutTextThatDoesNotParse() {
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(0, 0)));
    const QByteArray before = content(g->project);
    typeThePortMapOfTheSink(QStringLiteral("not a name"));

    int answered = 0;
    clickTextInNextMessageBox(QStringLiteral("Go Back"), &answered);
    action(QStringLiteral("Save"))->trigger();
    QCOMPARE(answered, 1);
    QCOMPARE(content(g->project), before);
    QCOMPARE(g->state->selected_instance(), QStringLiteral("sink_0"));
    QVERIFY(miniEditor()->toPlainText().contains(QStringLiteral("not a name")));

    clickTextInNextMessageBox(QStringLiteral("Continue Without It"), &answered);
    action(QStringLiteral("Save"))->trigger();
    QCOMPARE(answered, 2);
    QVERIFY(content(g->project).contains("sink_0"));
    QVERIFY(miniEditor()->toPlainText().contains(QStringLiteral("not a name")));
}

// The model refuses text with an error. To select another block replaced
// that text with the text of the other block.
void GuiTests::textThatDoesNotParseComesBackWithItsBlock() {
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(640, 0)));
    typeThePortMapOfTheSink(QStringLiteral("not a name"));

    g->state->set_selected_instance(QStringLiteral("source_0"));
    QVERIFY(!miniEditor()->toPlainText().contains(QStringLiteral("not a name")));
    g->state->set_selected_instance(QStringLiteral("sink_0"));
    QVERIFY(miniEditor()->toPlainText().contains(QStringLiteral("not a name")));

    // The corrected text goes into the design, and no old text stays.
    typeThePortMapOfTheSink(QStringLiteral("source_0.q"));
    g->state->set_selected_instance(QStringLiteral("source_0"));
    QCOMPARE(g->state->port_map_entry(QStringLiteral("sink_0"), QStringLiteral("d")),
             QStringLiteral("source_0.q"));
    g->state->set_selected_instance(QStringLiteral("sink_0"));
    QVERIFY(miniEditor()->toPlainText().contains(QStringLiteral("source_0.q")));

    // Another design does not get the text.
    typeThePortMapOfTheSink(QStringLiteral("not a name"));
    int answered = 0;
    clickTextInNextMessageBox(QStringLiteral("Continue Without It"), &answered);
    QTimer::singleShot(200, g->window.get(), [&answered]() {
        clickInNextMessageBox(QMessageBox::Save, &answered);
    });
    hdlc_test_open_project(g->window.get(), g->project);
    QCOMPARE(answered, 2);
    g->state->set_selected_instance(QStringLiteral("sink_0"));
    QVERIFY(!miniEditor()->toPlainText().contains(QStringLiteral("not a name")));
}

// A Shift-click adds a block to the selection or takes it out. The release
// handler of Qt then made the block the only selected one.
void GuiTests::shiftClickChangesTheSelectionOfBlocks() {
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(640, 0)));
    settle();
    g->view->zoomToFit();
    InstanceItem *a = block(QStringLiteral("source_0"));
    InstanceItem *b = block(QStringLiteral("sink_0"));
    QVERIFY(a && b);
    const auto click = [](InstanceItem *item, Qt::KeyboardModifiers modifiers) {
        QTest::mouseClick(g->view->viewport(), Qt::LeftButton, modifiers, center(item));
    };

    click(a, {});
    click(b, Qt::ShiftModifier);
    QVERIFY(a->isSelected() && b->isSelected());
    QCOMPARE(g->state->selected_instance(), QStringLiteral("sink_0"));

    // `b` leaves the selection, and the editor goes to a block that stays.
    click(b, Qt::ShiftModifier);
    QVERIFY(a->isSelected() && !b->isSelected());
    QCOMPARE(g->state->selected_instance(), QStringLiteral("source_0"));

    // Ctrl-click (Cmd on macOS) does the same.
    click(b, Qt::ControlModifier);
    QVERIFY(a->isSelected() && b->isSelected());
    click(b, Qt::ControlModifier);
    QVERIFY(a->isSelected() && !b->isSelected());
    QCOMPARE(g->state->selected_instance(), QStringLiteral("source_0"));

    // A click with no key selects one block.
    click(b, Qt::ShiftModifier);
    click(a, {});
    QVERIFY(a->isSelected() && !b->isSelected());
}

// The font of the theme has priority over the font of a widget. The editor
// showed its code in the proportional font of the theme.
void GuiTests::codeShowsInAMonospacedFontWithTheTheme() {
    const QString style = qApp->styleSheet();
    const QPalette palette = QApplication::palette();
    hdlc_test_apply_theme();
    auto *editor = g->window->findChild<QPlainTextEdit *>();
    QVERIFY(editor);
    editor->ensurePolished();
    const QFontMetrics code(editor->font());
    const QFontMetrics text(g->view->font());
    const int code_i = code.horizontalAdvance(QStringLiteral("iiii"));
    const int code_w = code.horizontalAdvance(QStringLiteral("WWWW"));
    const int text_i = text.horizontalAdvance(QStringLiteral("iiii"));
    const int text_w = text.horizontalAdvance(QStringLiteral("WWWW"));
    qApp->setStyleSheet(style);
    QApplication::setPalette(palette);
    QCOMPARE(code_i, code_w);
    QVERIFY(text_i < text_w);
}

// --- Tool runs ---------------------------------------------------------------

// The window starts a tool through the shell of the user (SHELL).
struct ShellOfTheTest {
    QByteArray before = qgetenv("SHELL");
    explicit ShellOfTheTest(const QString &path) { qputenv("SHELL", path.toLocal8Bit()); }
    ~ShellOfTheTest() { qputenv("SHELL", before); }
};

static QPushButton *button(const QString &text) {
    for (QPushButton *b : g->window->findChildren<QPushButton *>())
        if (b->text() == text)
            return b;
    return nullptr;
}

// Cancel stopped hdlc only, and the tool that hdlc had started went on. The
// shell of this test stands for hdlc: it starts a process that writes to a
// file until it is stopped.
void GuiTests::cancelStopsTheProcessesOfATool() {
    const QString alive = g->file(QStringLiteral("alive"));
    QFile script(g->file(QStringLiteral("shell.sh")));
    QVERIFY(script.open(QIODevice::WriteOnly));
    // 100 turns at most, so that a test that fails leaves no process.
    script.write(QStringLiteral("#!/bin/sh\n"
                                "(i=0; while [ $i -lt 100 ]; do echo x >> '%1'; sleep 0.05; i=$((i+1)); done) &\n"
                                "wait\n")
                     .arg(alive)
                     .toUtf8());
    script.close();
    QVERIFY(script.setPermissions(script.permissions() | QFileDevice::ExeOwner));
    const ShellOfTheTest shell(script.fileName());

    QAction *check = action(QStringLiteral("Check (elaborate)"));
    QVERIFY(check);
    check->trigger();
    QTRY_VERIFY(content(alive).size() > 0);
    QVERIFY(!check->isEnabled());
    QPushButton *cancel = button(QStringLiteral("Cancel"));
    QVERIFY(cancel && cancel->isEnabled());

    cancel->click();
    QTRY_VERIFY(check->isEnabled());
    QVERIFY(!cancel->isEnabled());
    const auto size = content(alive).size();
    QTest::qWait(300);
    QCOMPARE(content(alive).size(), size);
}

void GuiTests::toolThatDoesNotStartLeavesTheMenuOn() {
    const ShellOfTheTest shell(g->file(QStringLiteral("no_such_shell")));
    QAction *check = action(QStringLiteral("Check (elaborate)"));
    QVERIFY(check);
    check->trigger();
    QTRY_VERIFY(check->isEnabled());
    QVERIFY(!button(QStringLiteral("Cancel"))->isEnabled());
}

// --- The life of a pin -------------------------------------------------------

// A refused connection shows its pin in red for 500 ms. A connection makes
// the pins of the block again, and the timer then used a deleted pin. The
// error shows with a memory checker (valgrind, AddressSanitizer).
void GuiTests::pinThatGoesAwayStopsItsRedFlash() {
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(0, 0)));
    pin(QStringLiteral("sink_0"), QStringLiteral("d"))->flashRed(50);
    QVERIFY(g->state->set_port_map_entry(QStringLiteral("sink_0"), QStringLiteral("d"),
                                         QStringLiteral("'0'")));
    QTest::qWait(120);
    QCOMPARE(pinCount(block(QStringLiteral("sink_0"))), 2);
}

// The click that makes a wire comes to a pin, and the new wire makes the
// pins of the block again. The pin must stay until its handler returns.
void GuiTests::pinStaysUntilItsClickIsComplete() {
    struct Watch : QObject {
        bool *gone;
        explicit Watch(bool *g) : gone(g) {}
        ~Watch() override { *gone = true; }
    };
    struct WatchItem : QGraphicsRectItem {
        Watch watch;
        WatchItem(QGraphicsItem *parent, bool *gone) : QGraphicsRectItem(parent), watch(gone) {}
    };
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(0, 0)));
    PortPinItem *d = pin(QStringLiteral("sink_0"), QStringLiteral("d"));
    QVERIFY(d);
    // A child of the pin goes away with the pin.
    bool gone = false;
    new WatchItem(d, &gone);
    QVERIFY(g->state->set_port_map_entry(QStringLiteral("sink_0"), QStringLiteral("d"),
                                         QStringLiteral("'0'")));
    QVERIFY(!gone);
    QVERIFY(pin(QStringLiteral("sink_0"), QStringLiteral("d")) != d);
    QTRY_VERIFY(gone);
}

// --- What an edit leaves as it is --------------------------------------------

// Each edit makes the lists of the sidebar again. That opened each folded
// row and put the lists back to their start.
void GuiTests::sidebarKeepsItsFoldedRowsAndItsPlace() {
    for (int i = 0; i < 40; ++i)
        QVERIFY(g->state->add_instance(QStringLiteral("s%1").arg(i), QStringLiteral("sink")));
    settle();
    auto *tree = g->window->findChild<QTreeView *>();
    QVERIFY(tree);
    QScrollBar *bar = tree->verticalScrollBar();
    QVERIFY(bar->maximum() > 5);
    bar->setValue(5);
    const QString current = QStringLiteral("s7");
    g->state->set_selected_instance(current);
    const int place = bar->value();

    QVERIFY(g->state->set_port_map_entry(QStringLiteral("s0"), QStringLiteral("d"), QStringLiteral("'0'")));
    settle();
    QCOMPARE(bar->value(), place);
    QCOMPARE(tree->currentIndex().data(Qt::UserRole).toString(), current);

    tree->collapse(tree->model()->index(0, 0));
    QVERIFY(g->state->set_port_map_entry(QStringLiteral("s1"), QStringLiteral("d"), QStringLiteral("'0'")));
    settle();
    QVERIFY(!tree->isExpanded(tree->model()->index(0, 0)));
}

void GuiTests::undoKeepsAnOpenPortGroupAndTheEditor() {
    const QString name = QStringLiteral("sink_0");
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(0, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(0, 200)));
    QVERIFY(g->state->create_manual_bundle(name, QStringLiteral("bus"), QStringLiteral("d,e")));
    settle();
    g->state->set_selected_instance(name);
    block(name)->toggleBundleExpanded(QStringLiteral("bus"));
    QCOMPARE(pinCount(block(name)), 3);
    const QPointF other = modelPos(QStringLiteral("sink_1"));

    QVERIFY(g->state->set_port_map_entry(name, QStringLiteral("d"), QStringLiteral("'0'")));
    QVERIFY(g->state->undo());
    settle();
    QCOMPARE(pinCount(block(name)), 3);
    QVERIFY(block(name)->bundleExpanded(QStringLiteral("bus")));
    // The open group does not move the other blocks of the design.
    QCOMPARE(modelPos(QStringLiteral("sink_1")), other);
    QPlainTextEdit *editor = g->window->findChild<QPlainTextEdit *>();
    QVERIFY(editor->toPlainText().contains(QStringLiteral("port map")));
}

// The design holds the place of a top-level port. A port with the same name
// in the next design got the place of the last design, and no file had it.
void GuiTests::placeOfATopLevelPortStaysInItsDesign() {
    const auto port = []() -> TopPortItem * {
        for (QGraphicsItem *item : g->view->scene()->items())
            if (auto *top = dynamic_cast<TopPortItem *>(item))
                return top;
        return nullptr;
    };
    const auto make = [](const QString &path) {
        QVERIFY(g->state->new_project_at(path, 0));
        QVERIFY(g->state->add_library_path(g->file(QStringLiteral("sink.vhd"))));
        QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(0, -100)));
        QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(0, 300)));
        QCOMPARE(g->state->promote_port_to_top(QStringLiteral("sink_0"), QStringLiteral("d")),
                 QStringLiteral("d"));
        QVERIFY(g->state->save_project());
    };
    const QString first = g->file(QStringLiteral("first.hdlc"));
    const QString second = g->file(QStringLiteral("second.hdlc"));
    make(second);
    make(first);
    hdlc_test_open_project(g->window.get(), second);
    QVERIFY(port());
    const qreal start = port()->pos().y();
    hdlc_test_open_project(g->window.get(), first);
    const QPoint from = onCanvas(port()->mapToScene(QPointF(-6, 0)));
    const QPoint to = onCanvas(port()->mapToScene(QPointF(-6, 150)));
    pressAndMove(from, to);
    QTest::mouseRelease(g->view->viewport(), Qt::LeftButton, {}, to);
    settle();
    const qreal moved = port()->pos().y();
    QVERIFY(std::abs(moved - start) > 50);

    // An edit and its undo keep the place.
    QVERIFY(g->state->set_port_map_entry(QStringLiteral("sink_0"), QStringLiteral("e"), QStringLiteral("'0'")));
    QVERIFY(g->state->undo());
    settle();
    QCOMPARE(port()->pos().y(), moved);

    QVERIFY(g->state->save_project());
    hdlc_test_open_project(g->window.get(), second);
    settle();
    QCOMPARE(port()->pos().y(), start);
    // The file of the first design has the place.
    hdlc_test_open_project(g->window.get(), first);
    settle();
    QCOMPARE(port()->pos().y(), moved);

    // The drag was one undo step; a new one goes back with Undo.
    const QPoint grab = onCanvas(port()->mapToScene(QPointF(-6, 0)));
    pressAndMove(grab, grab - QPoint(0, 60));
    QTest::mouseRelease(g->view->viewport(), Qt::LeftButton, {}, grab - QPoint(0, 60));
    settle();
    QVERIFY(port()->pos().y() < moved - 20);
    QVERIFY(g->state->getDirty());
    QVERIFY(g->state->undo());
    settle();
    QCOMPARE(port()->pos().y(), moved);
    QVERIFY(!g->state->getDirty());
}

// A pin has one entry for its connection. A second connection of the pin
// wrote over the first one, so the pin left its net and took other pins with
// it. Now the two nets become one. Alt-click takes off one pin only.
void GuiTests::connectionJoinsTheNetsAndAltClickTakesOnePinOff() {
    QVERIFY(g->view->placeModule(QStringLiteral("source"), QPointF(0, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(640, 0)));
    QVERIFY(g->view->placeModule(QStringLiteral("sink"), QPointF(640, 400)));
    QVERIFY(!g->state->promote_port_to_top(QStringLiteral("source_0"), QStringLiteral("q")).isEmpty());
    settle();
    g->view->zoomToFit();
    const auto click = [](const char *inst, const char *port, Qt::KeyboardModifiers modifiers = {}) {
        PortPinItem *p = pin(QString::fromLatin1(inst), QString::fromLatin1(port));
        QTest::mouseClick(g->view->viewport(), Qt::LeftButton, modifiers, tip(p));
        settle();
    };
    const auto pinsOnTheNet = []() {
        int count = 0;
        const QString net = g->state->wire_count() > 0 ? g->state->wire_net(0) : QString();
        for (int i = 0; i < g->state->wire_count(); ++i)
            count += g->state->wire_net(i) == net ? 1 : 0;
        return count + 1; // one wire for each pin after the first
    };

    // The output has the top-level port `q`, and then a load.
    click("source_0", "q");
    click("sink_0", "d");
    QCOMPARE(pinsOnTheNet(), 3);
    // Two loads that are joined, and then one of them to a pin on the net.
    click("sink_1", "d");
    click("sink_1", "e");
    QTest::keyClick(g->view->viewport(), Qt::Key_Escape);
    click("sink_1", "e");
    click("sink_0", "d");
    QCOMPARE(pinsOnTheNet(), 5);
    QCOMPARE(g->state->wire_count(), 4);
    QCOMPARE(g->state->validation_error_count(), 0);

    // The output is the pin that holds the net together.
    click("source_0", "q", Qt::AltModifier);
    QVERIFY(!g->state->pin_is_connected(QStringLiteral("source_0.q")));
    QCOMPARE(pinsOnTheNet(), 4);
    QVERIFY(g->state->undo());
    settle();
    QCOMPARE(pinsOnTheNet(), 5);

    // The menu does the same, and so does Alt-click on a top-level port.
    int chosen = 0;
    chooseFromNextMenu(QStringLiteral("Disconnect from Net"), &chosen);
    const QPoint at = tip(pin(QStringLiteral("sink_0"), QStringLiteral("d")));
    QContextMenuEvent menu(QContextMenuEvent::Mouse, at, g->view->viewport()->mapToGlobal(at));
    QApplication::sendEvent(g->view->viewport(), &menu);
    QTRY_VERIFY(!g->state->pin_is_connected(QStringLiteral("sink_0.d")));
    QCOMPARE(chosen, 1);
    QCOMPARE(pinsOnTheNet(), 4);

    TopPortItem *top = nullptr;
    for (QGraphicsItem *item : g->view->scene()->items())
        if (auto *port = dynamic_cast<TopPortItem *>(item))
            top = port;
    QVERIFY(top);
    // Shift-click selects the port. The release does not start a wire.
    const QPoint port = onCanvas(top->tipScenePos());
    QTest::mouseClick(g->view->viewport(), Qt::LeftButton, Qt::ShiftModifier, port);
    QVERIFY(top->isSelected());
    QVERIFY(!top->armedState());
    QTest::mouseClick(g->view->viewport(), Qt::LeftButton, Qt::AltModifier, port);
    settle();
    QVERIFY(!g->state->pin_is_connected(QStringLiteral("top:q")));
    QCOMPARE(pinsOnTheNet(), 3);
}

// A trackpad sends the distance of the fingers in pixels. The view took it
// as steps of a mouse wheel, and the canvas went about three times as far.
void GuiTests::trackpadMovesTheCanvasByTheDistanceOfTheFingers() {
    QWidget *viewport = g->view->viewport();
    const auto scroll = [viewport](QPoint pixels, Qt::KeyboardModifiers modifiers, Qt::ScrollPhase phase) {
        const QPoint at = viewport->rect().center();
        QWheelEvent event(at, viewport->mapToGlobal(at), pixels, pixels * 2, Qt::NoButton, modifiers, phase,
                          false);
        QApplication::sendEvent(viewport, &event);
    };
    const QPoint before(g->view->horizontalScrollBar()->value(), g->view->verticalScrollBar()->value());
    scroll(QPoint(30, -60), {}, Qt::ScrollUpdate);
    QCOMPARE(QPoint(g->view->horizontalScrollBar()->value(), g->view->verticalScrollBar()->value()),
             before + QPoint(-30, 60));

    // The scroll after the fingers left the trackpad does not zoom.
    const qreal zoom = g->view->transform().m11();
    scroll(QPoint(0, 60), Qt::ControlModifier, Qt::ScrollMomentum);
    QCOMPARE(g->view->transform().m11(), zoom);
    scroll(QPoint(0, 60), Qt::ControlModifier, Qt::ScrollUpdate);
    QCOMPARE(g->view->transform().m11(), zoom * std::pow(kZoomStep, 60 * kTrackpadZoomSpeed / 120.0));
}

void GuiTests::eachSidebarHidesAndComesBack() {
    auto *sidebar = g->window->findChild<QWidget *>(QStringLiteral("sidebar"));
    QVERIFY(sidebar && sidebar->isVisible());
    const int width = sidebar->width();
    const int canvas = g->view->width();
    QAction *toggle = action(QStringLiteral("Sidebar"));
    toggle->trigger();
    settle();
    QVERIFY(!sidebar->isVisible());
    QVERIFY(g->view->width() > canvas);
    // The editor on the right does not bring the left sidebar back.
    QAction *editor = action(QStringLiteral("Editor"));
    editor->trigger();
    settle();
    QVERIFY(!sidebar->isVisible());
    editor->trigger();
    toggle->trigger();
    settle();
    QVERIFY(sidebar->isVisible());
    QVERIFY(sidebar->width() >= std::min(width, 200));
}

extern "C" int run_gui_tests() {
    // The platform is fixed here, so that no call of the tests can open a
    // window on the screen.
    static char arg0[] = "hdlc-gui-tests";
    static char arg1[] = "-platform";
    static char arg2[] = "offscreen";
    static char *argv[] = {arg0, arg1, arg2, nullptr};
    static int argc = 3;
    QApplication app(argc, argv);
    if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
        qCritical("the GUI tests run only with the offscreen platform");
        return 1;
    }

    // The window keeps its settings with QSettings. The tests must not
    // read or change the settings of the user.
    QTemporaryDir settings_dir;
    hdlc_test_keep_settings_in(settings_dir.path());

    // A dialog that no test answers must not stop the run for ever.
    QTimer::singleShot(120000, &app, []() { qFatal("the GUI tests did not end in 120 s"); });

    GuiTests tests;
    return QTest::qExec(&tests, QStringList{QString::fromLatin1(arg0)});
}
