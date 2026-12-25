#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QFileSystemWatcher>
#include <QFont>
#include <QFontMetrics>
#include <QFormLayout>
#include <QGraphicsEllipseItem>
#include <QGraphicsPathItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsSceneContextMenuEvent>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>
#include <QGuiApplication>
#include <QHash>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QListWidget>
#include <QMainWindow>
#include <QMap>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QObject>
#include <QPainter>
#include <QCoreApplication>
#include <QDockWidget>
#include <QFontDatabase>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPalette>
#include <QPen>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStringListModel>
#include <QStyleOptionGraphicsItem>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QTimer>
#include <QToolBar>
#include <QToolTip>
#include <QTreeView>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>
#include <functional>
#include <memory>

#ifdef Q_OS_UNIX
#include <csignal>
#include <unistd.h>
#endif

#include "hdl-compose/src/gui/bridge.cxxqt.h"

#include "canvas_constants.h"
#include "canvas.h"
#include "floorplan.h"
#include "items.h"

namespace {

using namespace hdlc;

// --- Settings ----------------------------------------------------------------
//
// Each read and each write of the settings uses AppSettings. With the native
// format it is the same as QSettings("hdl-compose", "hdl-compose"). The tests
// and HDLC_SETTINGS_DIR change the format to a file in a folder
// (keep_settings_in). QSettings(organization, application) always uses the
// native format and ignores QSettings::setDefaultFormat; with that
// constructor the tests wrote the recent designs and the window geometry
// into the settings of the user.
QSettings::Format g_settings_format = QSettings::NativeFormat;

struct AppSettings : QSettings {
    AppSettings()
        : QSettings(g_settings_format, QSettings::UserScope, QStringLiteral("hdl-compose"),
                    QStringLiteral("hdl-compose")) {}
};

// From here the window keeps its settings in a file below `dir`, and does
// not read or change the settings of the user.
void keep_settings_in(const QString &dir) {
    g_settings_format = QSettings::IniFormat;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir);
}

void apply_material_dark_theme(QApplication &app) {
    QPalette palette;
    palette.setColor(QPalette::Window, QColor(24, 26, 28));
    palette.setColor(QPalette::WindowText, QColor(220, 222, 226));
    palette.setColor(QPalette::Base, QColor(30, 32, 35));
    palette.setColor(QPalette::AlternateBase, QColor(38, 41, 45));
    palette.setColor(QPalette::ToolTipBase, QColor(46, 49, 53));
    palette.setColor(QPalette::ToolTipText, QColor(220, 222, 226));
    palette.setColor(QPalette::Text, QColor(220, 222, 226));
    palette.setColor(QPalette::Button, QColor(40, 43, 47));
    palette.setColor(QPalette::ButtonText, QColor(220, 222, 226));
    palette.setColor(QPalette::BrightText, QColor(240, 95, 80));
    palette.setColor(QPalette::Link, QColor(120, 168, 240));
    palette.setColor(QPalette::Highlight, QColor(80, 142, 224));
    palette.setColor(QPalette::HighlightedText, QColor(245, 247, 250));
    app.setPalette(palette);

    app.setStyleSheet(QStringLiteral(
        "* { font-family: 'Inter', 'SF Pro Text', 'Segoe UI', sans-serif; }"
        // A font of the style sheet has priority over setFont, so the widgets
        // that show code need a rule of their own (see show_as_code).
        "*[code=\"true\"] { font-family: 'Menlo', 'Consolas', 'DejaVu Sans Mono', monospace; }"
        "QMainWindow { background: #18191c; }"
        "QToolBar { background: #1c1e22; border: 0; padding: 4px; spacing: 4px; }"
        "QToolButton { background: transparent; color: #c8cad0; padding: 5px 10px; border-radius: 4px; }"
        "QToolButton:hover { background: #2a2d32; }"
        "QToolButton:pressed { background: #353940; }"
        "QStatusBar { background: #1c1e22; color: #9aa0aa; border-top: 1px solid #2a2d32; }"
        "QMenuBar { background: #1c1e22; color: #c8cad0; }"
        "QMenuBar::item:selected { background: #2a2d32; }"
        "QMenu { background: #1f2125; color: #c8cad0; border: 1px solid #2a2d32; }"
        "QMenu::item:selected { background: #2a2d32; }"
        "QListView, QTreeView { background: #1c1e22; alternate-background-color: #1f2125;"
        " color: #c8cad0; border: 1px solid #2a2d32; selection-background-color: #324b6f;"
        " selection-color: #f5f7fa; outline: 0; }"
        "QListView::item, QTreeView::item { padding: 3px 6px; }"
        "QSplitter::handle { background: #2a2d32; }"
        "QPlainTextEdit, QTextEdit, QLineEdit { background: #1a1c20; color: #d6d8de;"
        " border: 1px solid #2a2d32; border-radius: 3px; selection-background-color: #324b6f; }"
        "QPushButton { background: #2a2d32; color: #d6d8de; border: 1px solid #34373d;"
        " padding: 4px 12px; border-radius: 4px; }"
        "QPushButton:hover { background: #34373d; }"
        "QPushButton:pressed { background: #232529; }"
        "QPushButton:default { border: 1px solid #4a73a8; }"
        "QScrollBar:vertical { background: #1c1e22; width: 10px; margin: 0; }"
        "QScrollBar::handle:vertical { background: #34373d; border-radius: 4px; min-height: 24px; }"
        "QScrollBar::handle:vertical:hover { background: #44474d; }"
        "QScrollBar:horizontal { background: #1c1e22; height: 10px; margin: 0; }"
        "QScrollBar::handle:horizontal { background: #34373d; border-radius: 4px; min-width: 24px; }"
        "QScrollBar::handle:horizontal:hover { background: #44474d; }"
        "QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }"
        "QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }"
        "QGraphicsView { background: #131416; border: 0; }"
        "QHeaderView::section { background: #1c1e22; color: #9aa0aa; padding: 4px;"
        " border: 0; border-right: 1px solid #2a2d32; border-bottom: 1px solid #2a2d32; }"
    ));
}

// Give a widget the monospaced font of the style sheet. The size stays.
void show_as_code(QWidget *widget) {
    widget->setProperty("code", true);
}

void show_state_error(QWidget *parent, AppState *state, const QString &title) {
    QString msg = state->last_error();
    if (msg.isEmpty()) {
        msg = QStringLiteral("unknown error");
    }
    QMessageBox::critical(parent, title, msg);
}

void update_window_title(QMainWindow *window, AppState *state) {
    QString project = state->getProject_name();
    if (project.isEmpty()) {
        window->setWindowTitle(QStringLiteral("HDL Compose"));
    } else {
        QString suffix = state->getDirty() ? QStringLiteral(" *") : QString();
        window->setWindowTitle(QStringLiteral("HDL Compose — %1%2").arg(project, suffix));
    }
}

QIcon make_dirty_icon() {
    QPixmap px(12, 12);
    px.fill(Qt::transparent);
    QPainter painter(&px);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(220, 60, 60));
    painter.drawEllipse(1, 1, 10, 10);
    return QIcon(px);
}

} // anonymous namespace
namespace hdlc {
int find_instance_index(AppState *state, const QString &name) {
    // Lookup happens Rust-side: one FFI call instead of N QString
    // conversions across the boundary.
    return state->instance_index(name);
}
} // namespace hdlc
namespace {
using namespace hdlc;

// allocate_instance_name moved to canvas.cpp (its sole caller).

// PortPinItem, BundlePinItem, InstanceItem, TopPortItem, PinSide enum,
// format_width and find_instance_index helpers all live in items.h. The
// `using namespace hdlc;` directive above brings them in by bare name.
// Out-of-line method definitions for those classes are wrapped in
// `namespace hdlc { ... }` later in this file.

// --- PortPinItem / BundlePinItem / InstanceItem out-of-line impls -----------

} // anonymous namespace

namespace {
using namespace hdlc;

// --- Library view (drag source) ---------------------------------------------

class LibraryView : public QListView {
  public:
    explicit LibraryView(QWidget *parent = nullptr) : QListView(parent) {
        setDragEnabled(true);
        setDragDropMode(QAbstractItemView::DragOnly);
        setSelectionMode(QAbstractItemView::SingleSelection);
        setEditTriggers(QAbstractItemView::NoEditTriggers);
        setTextElideMode(Qt::ElideRight);
        setSelectionBehavior(QAbstractItemView::SelectRows);
    }

    // Called with the module name on double-click or Return/Enter.
    void setOnActivate(std::function<void(const QString &)> cb) { m_on_activate = std::move(cb); }

  protected:
    void mouseDoubleClickEvent(QMouseEvent *event) override {
        activate(indexAt(event->pos()));
        event->accept();
    }

    void keyPressEvent(QKeyEvent *event) override {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            activate(currentIndex());
            event->accept();
            return;
        }
        QListView::keyPressEvent(event);
    }

    void startDrag(Qt::DropActions supportedActions) override {
        QModelIndexList indexes = selectedIndexes();
        if (indexes.isEmpty()) {
            return;
        }
        // The text of a row can have a mark; the module name is the data.
        QString module = indexes.first().data(Qt::UserRole).toString();
        auto *mime = new QMimeData;
        mime->setData(QString::fromLatin1(kModuleMimeType), module.toUtf8());
        mime->setText(module);
        auto *drag = new QDrag(this);
        drag->setMimeData(mime);
        drag->exec(supportedActions, Qt::CopyAction);
    }

  private:
    void activate(const QModelIndex &index) {
        if (index.isValid() && m_on_activate) {
            m_on_activate(index.data(Qt::UserRole).toString());
        }
    }

    std::function<void(const QString &)> m_on_activate;
};

// --- Sidebar model rebuild helpers ------------------------------------------

void rebuild_tree_model(QStandardItemModel *model, AppState *state, const QIcon &dirty_icon) {
    model->clear();
    if (!state->has_project()) {
        return;
    }
    auto *root = new QStandardItem(state->getProject_name());
    root->setEditable(false);
    root->setData(QStringLiteral(""), Qt::UserRole);
    model->appendRow(root);

    int count = state->instance_count();
    for (int i = 0; i < count; ++i) {
        QString name = state->instance_name(i);
        QString module = state->instance_module(i);
        auto *item = new QStandardItem(QStringLiteral("%1 : %2").arg(name, module));
        item->setEditable(false);
        item->setData(name, Qt::UserRole);
        if (state->instance_is_dirty(i)) {
            item->setIcon(dirty_icon);
        }
        root->appendRow(item);

        // Dependencies as child rows
        int dc = state->instance_dependency_count(i);
        for (int d = 0; d < dc; ++d) {
            QString dep_name = state->instance_dependency_name(i, d);
            bool present = state->instance_dependency_present(i, d);
            QString label = present ? dep_name : QStringLiteral("\u26A0 %1").arg(dep_name); // ⚠ prefix
            auto *dep_item = new QStandardItem(label);
            dep_item->setEditable(false);
            dep_item->setSelectable(false);
            // Empty UserRole — clicking a dep row shouldn't trigger selection
            dep_item->setData(QStringLiteral(""), Qt::UserRole);
            if (!present) {
                dep_item->setData(QVariant(QColor(220, 60, 60)), Qt::ForegroundRole);
                dep_item->setToolTip(QStringLiteral("Module not in library"));
            } else {
                dep_item->setToolTip(QStringLiteral("Module %1 present in library").arg(dep_name));
            }
            item->appendRow(dep_item);
        }
    }
}

// The library list: each module of the library, and then each design of the
// folder that the open design can place and does not have yet. To place
// such a design brings its files into the library. A module that a design
// of the folder generates has the mark "(design)".
void rebuild_library_model(QStandardItemModel *model, AppState *state) {
    model->clear();
    const QFileInfo open(state->current_project_path());
    QSet<QString> design_modules;
    QStringList offered;
    const int dc = state->design_count();
    for (int i = 0; i < dc; ++i) {
        if (QFileInfo(state->design_path(i)) == open) {
            continue;
        }
        design_modules.insert(state->design_module(i));
        if (state->design_note(i).isEmpty()) {
            offered << state->design_module(i);
        }
    }
    auto add_row = [&](const QString &module) {
        const bool design = design_modules.contains(module);
        auto *item = new QStandardItem(design ? QStringLiteral("%1 (design)").arg(module) : module);
        item->setEditable(false);
        item->setData(module, Qt::UserRole);
        model->appendRow(item);
    };
    const int lc = state->library_module_count();
    for (int i = 0; i < lc; ++i) {
        const QString module = state->library_module_name(i);
        offered.removeAll(module);
        add_row(module);
    }
    for (const QString &module : offered) {
        add_row(module);
    }
}

static QString default_open_dir() {
    AppSettings settings;
    QString dir = settings.value(QStringLiteral("default_open_dir")).toString().trimmed();
    if (dir.isEmpty()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    }
    return dir;
}

// Where file dialogs open: the loaded project's own directory beats the
// configured default — "near my .hdlc" is almost always the right start.
static QString dialog_start_dir(AppState *state) {
    if (state) {
        QString p = state->current_project_path();
        if (!p.isEmpty()) {
            QString dir = QFileInfo(p).absolutePath();
            if (!dir.isEmpty() && QDir(dir).exists())
                return dir;
        }
    }
    return default_open_dir();
}

// --- Recent projects (QSettings-backed MRU list) -----------------------------

constexpr int kMaxRecentProjects = 8;

// The time from a change of the project to the write of its recovery file.
// The timer does not start again while it runs, so a series of changes
// gives one write, and a stop of the program loses 12 seconds at most.
constexpr int kAutosaveDelayMs = 12000;

QStringList recent_projects() {
    AppSettings settings;
    return settings.value(QStringLiteral("recent_projects")).toStringList();
}

void add_recent_project(const QString &path) {
    AppSettings settings;
    QStringList list = settings.value(QStringLiteral("recent_projects")).toStringList();
    list.removeAll(path);
    list.prepend(path);
    while (list.size() > kMaxRecentProjects) {
        list.removeLast();
    }
    settings.setValue(QStringLiteral("recent_projects"), list);
}

static QString sh_quote(const QString &s) {
    QString escaped = s;
    escaped.replace(QStringLiteral("'"), QStringLiteral("'\\''"));
    return QStringLiteral("'") + escaped + QStringLiteral("'");
}

// The process that opens a source file for Goto Source.
struct EditorLaunch {
    QString program;
    QStringList args;
    // The command line of the editor, for a message.
    QString line;
    // True for AppleScript: the process ends at once, and its exit status
    // says if the terminal took the command.
    bool reports_failure = false;
};

// Make the process for the editor command and the terminal of the settings.
//
// The command is a command template for the shell: {file} is the
// shell-quoted absolute path, which goes to the end of a command with no
// {file}.
//
// The terminal is empty for an editor with a window of its own. For an
// editor that needs a terminal (nvim, vim) it is one of:
// - "iTerm2" or "Terminal" (macOS). These applications take no command on a
//   command line. AppleScript opens a window and types the command into its
//   shell. The command is an argument of the script, not a part of its text,
//   so it needs no AppleScript quoting.
// - The command of a terminal that runs its arguments, e.g. "kitty -e".
EditorLaunch editor_launch(const QString &command, const QString &terminal, const QString &source_path) {
    EditorLaunch launch;
    const QString quoted = sh_quote(QFileInfo(source_path).absoluteFilePath());
    launch.line = command;
    if (launch.line.contains(QStringLiteral("{file}"))) {
        launch.line.replace(QStringLiteral("{file}"), quoted);
    } else {
        launch.line += QChar(' ');
        launch.line += quoted;
    }

#ifdef Q_OS_MACOS
    QString script;
    if (terminal.compare(QStringLiteral("iTerm2"), Qt::CaseInsensitive) == 0 ||
        terminal.compare(QStringLiteral("iTerm"), Qt::CaseInsensitive) == 0) {
        script = QStringLiteral("on run argv\n"
                                "tell application \"iTerm\"\n"
                                "activate\n"
                                "set editor_window to (create window with default profile)\n"
                                "tell current session of editor_window to write text (item 1 of argv)\n"
                                "end tell\n"
                                "end run");
    } else if (terminal.compare(QStringLiteral("Terminal"), Qt::CaseInsensitive) == 0) {
        script = QStringLiteral("on run argv\n"
                                "tell application \"Terminal\"\n"
                                "activate\n"
                                "do script (item 1 of argv)\n"
                                "end tell\n"
                                "end run");
    }
    if (!script.isEmpty()) {
        launch.program = QStringLiteral("/usr/bin/osascript");
        // "&& exit" ends the shell of the new window when the editor ends
        // with no error, so that the window can close.
        launch.args = {QStringLiteral("-e"), script, launch.line + QStringLiteral(" && exit")};
        launch.reports_failure = true;
        return launch;
    }
#endif

    if (!terminal.isEmpty()) {
        launch.line = terminal + QChar(' ') + launch.line;
    }
#ifdef Q_OS_WIN
    launch.program = QStringLiteral("cmd");
    launch.args = {QStringLiteral("/C"), launch.line};
#else
    // Login shell so the user's PATH applies even when the app was launched
    // from Finder/desktop rather than a terminal.
    launch.program = qEnvironmentVariable("SHELL");
    if (launch.program.isEmpty())
        launch.program = QStringLiteral("/bin/sh");
    launch.args = {QStringLiteral("-l"), QStringLiteral("-c"), launch.line};
#endif
    return launch;
}

// Open a source file in the editor of the settings (see editor_launch).
void launch_goto_source(QWidget *parent, const QString &source_path) {
    if (source_path.isEmpty()) {
        QMessageBox::information(parent, QStringLiteral("Goto Source"), QStringLiteral("Source path unavailable."));
        return;
    }
    AppSettings settings;
    const QString cmd = settings.value(QStringLiteral("editor_command")).toString().trimmed();
    if (cmd.isEmpty()) {
        QMessageBox::information(
            parent, QStringLiteral("Goto Source"),
            QStringLiteral("No external editor configured. Set one in File → Preferences.\n\n"
                           "The command runs through your shell; {file} is the source path.\n"
                           "Examples:  code -g {file}   ·   zed {file}   ·   nvim {file}\n"
                           "An editor that needs a terminal also needs the terminal setting."));
        return;
    }
    const QString terminal = settings.value(QStringLiteral("editor_terminal")).toString().trimmed();
    const EditorLaunch launch = editor_launch(cmd, terminal, source_path);

    if (!launch.reports_failure) {
        if (!QProcess::startDetached(launch.program, launch.args)) {
            QMessageBox::warning(parent, QStringLiteral("Goto Source"),
                                 QStringLiteral("Failed to launch: %1").arg(launch.line));
        }
        return;
    }
    // The script ends when the terminal has the command. The window does
    // not wait for it: the first run can show a permission question of
    // macOS. A failure comes back as an exit status with a message.
    auto *process = new QProcess(parent);
    const auto failed = [parent, process, terminal, line = launch.line](const QString &reason) {
        QMessageBox::warning(parent, QStringLiteral("Goto Source"),
                             QStringLiteral("Failed to launch %1 in %2:\n%3").arg(line, terminal, reason));
        process->deleteLater();
    };
    QObject::connect(process, &QProcess::errorOccurred, parent, [process, failed](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            failed(process->errorString());
    });
    QObject::connect(process, &QProcess::finished, parent,
                     [process, failed](int exit_code, QProcess::ExitStatus status) {
                         if (status == QProcess::NormalExit && exit_code == 0) {
                             process->deleteLater();
                             return;
                         }
                         QString reason = QString::fromLocal8Bit(process->readAllStandardError()).trimmed();
                         if (reason.isEmpty())
                             reason = QStringLiteral("exit code %1").arg(exit_code);
                         failed(reason);
                     });
    process->start(launch.program, launch.args);
}

bool prompt_new_project(QWidget *parent, QString &out_name, int &out_lang) {
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("New Design"));

    auto *name_edit = new QLineEdit(&dlg);
    name_edit->setPlaceholderText(QStringLiteral("top_level"));

    auto *lang_combo = new QComboBox(&dlg);
    lang_combo->addItem(QStringLiteral("VHDL"), 0);
    lang_combo->addItem(QStringLiteral("SystemVerilog"), 1);
    // `out_lang` comes in as the language to show first.
    lang_combo->setCurrentIndex(lang_combo->findData(out_lang));

    auto *form = new QFormLayout;
    form->addRow(QStringLiteral("&Name:"), name_edit);
    form->addRow(QStringLiteral("&Language:"), lang_combo);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    auto *layout = new QVBoxLayout(&dlg);
    layout->addLayout(form);
    layout->addWidget(buttons);

    if (dlg.exec() != QDialog::Accepted) {
        return false;
    }
    out_name = name_edit->text().trimmed();
    if (out_name.isEmpty()) {
        out_name = QStringLiteral("top_level");
    }
    out_lang = lang_combo->currentData().toInt();
    return true;
}

void prompt_preferences(QWidget *parent) {
    AppSettings settings;

    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Preferences"));

    auto *editor_edit = new QLineEdit(&dlg);
    editor_edit->setText(settings.value(QStringLiteral("editor_command"), QString()).toString());
    editor_edit->setObjectName(QStringLiteral("editor_command_edit"));
    editor_edit->setPlaceholderText(QStringLiteral("code -g {file}  ·  zed {file}  ·  nvim {file}"));
    editor_edit->setToolTip(QStringLiteral(
        "Runs through your shell exactly as typed in a terminal. {file} is replaced "
        "with the source path (appended if omitted). For an editor that needs a terminal "
        "(nvim, vim), give the terminal in the field below."));

    // The terminal for an editor that has no window of its own. Empty for
    // an editor with a window.
    auto *terminal_combo = new QComboBox(&dlg);
    terminal_combo->setObjectName(QStringLiteral("editor_terminal_combo"));
    terminal_combo->setEditable(true);
    terminal_combo->addItem(QString());
#ifdef Q_OS_MACOS
    terminal_combo->addItems({QStringLiteral("iTerm2"), QStringLiteral("Terminal")});
#endif
    terminal_combo->addItems(
        {QStringLiteral("kitty -e"), QStringLiteral("alacritty -e"), QStringLiteral("wezterm start --")});
    terminal_combo->setCurrentText(settings.value(QStringLiteral("editor_terminal"), QString()).toString());
    terminal_combo->lineEdit()->setPlaceholderText(QStringLiteral("none: the editor has a window of its own"));
    terminal_combo->setToolTip(QStringLiteral(
        "The terminal that runs the editor command. Leave it empty for an editor with a window "
        "of its own. Choose a terminal from the list, or type the command of a terminal that "
        "runs its arguments, e.g. \"kitty -e\"."));

    auto *default_dir_edit = new QLineEdit(&dlg);
    default_dir_edit->setText(settings.value(QStringLiteral("default_open_dir"), QString()).toString());
    default_dir_edit->setPlaceholderText(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
    auto *browse_btn = new QPushButton(QStringLiteral("Browse..."), &dlg);
    QObject::connect(browse_btn, &QPushButton::clicked, &dlg, [&dlg, default_dir_edit]() {
        QString seed = default_dir_edit->text();
        if (seed.isEmpty()) {
            seed = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
        }
        QString picked = QFileDialog::getExistingDirectory(&dlg, QStringLiteral("Default Open Directory"), seed);
        if (!picked.isEmpty()) {
            default_dir_edit->setText(picked);
        }
    });
    auto *dir_row = new QHBoxLayout;
    dir_row->addWidget(default_dir_edit);
    dir_row->addWidget(browse_btn);

    auto *form = new QFormLayout;
    form->addRow(QStringLiteral("&External editor command:"), editor_edit);
    form->addRow(QStringLiteral("Editor &terminal:"), terminal_combo);
    form->addRow(QStringLiteral("&Default open directory:"), dir_row);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    auto *layout = new QVBoxLayout(&dlg);
    layout->addLayout(form);
    layout->addWidget(buttons);

    if (dlg.exec() == QDialog::Accepted) {
        settings.setValue(QStringLiteral("editor_command"), editor_edit->text());
        settings.setValue(QStringLiteral("editor_terminal"), terminal_combo->currentText().trimmed());
        settings.setValue(QStringLiteral("default_open_dir"), default_dir_edit->text().trimmed());
    }
}

} // namespace

namespace {

using namespace hdlc;

// Tab on the completer popup accepts the highlighted candidate. Default
// QCompleter binds Return only.
class TabAcceptFilter : public QObject {
  public:
    TabAcceptFilter(QCompleter *c, QObject *parent) : QObject(parent), m_completer(c) {}

  protected:
    bool eventFilter(QObject *obj, QEvent *ev) override {
        if (ev->type() == QEvent::KeyPress) {
            auto *ke = static_cast<QKeyEvent *>(ev);
            if (ke->key() == Qt::Key_Tab && m_completer->popup()->isVisible()) {
                QModelIndex idx = m_completer->popup()->currentIndex();
                if (!idx.isValid()) {
                    idx = m_completer->completionModel()->index(0, 0);
                }
                if (idx.isValid()) {
                    QString text = idx.data(Qt::EditRole).toString();
                    m_completer->popup()->hide();
                    emit m_completer->activated(text);
                }
                return true;
            }
        }
        return QObject::eventFilter(obj, ev);
    }

  private:
    QCompleter *m_completer;
};

// Focus-out → commit. QPlainTextEdit has no direct focusOut signal.
class FocusOutFilter : public QObject {
  public:
    FocusOutFilter(std::function<void()> on_focus_out, QObject *parent)
        : QObject(parent), m_cb(std::move(on_focus_out)) {}

  protected:
    bool eventFilter(QObject *obj, QEvent *ev) override {
        if (ev->type() == QEvent::FocusOut)
            m_cb();
        return QObject::eventFilter(obj, ev);
    }

  private:
    std::function<void()> m_cb;
};

// Underlines the RHS of port-map lines that fail validation. The set of
// bad line indices is recomputed (Rust-side) on every idle parse.
class MiniEditorHighlighter : public QSyntaxHighlighter {
  public:
    explicit MiniEditorHighlighter(QTextDocument *doc) : QSyntaxHighlighter(doc) {}

    void setErrorLines(const QSet<int> &lines) {
        if (lines == m_error_lines)
            return;
        m_error_lines = lines;
        rehighlight();
    }

  protected:
    void highlightBlock(const QString &text) override {
        int blk = currentBlock().blockNumber();
        if (!m_error_lines.contains(blk))
            return;
        QTextCharFormat fmt;
        fmt.setUnderlineColor(QColor(220, 60, 60));
        fmt.setUnderlineStyle(QTextCharFormat::WaveUnderline);
        int start = 0;
        int len = text.length();
        int arrow = text.indexOf(QStringLiteral("=>"));
        if (arrow >= 0) {
            // VHDL form: underline RHS after `=>`.
            start = arrow + 2;
            while (start < text.length() && text[start].isSpace())
                ++start;
            len = text.length() - start;
        } else {
            // SV form `.name(value)`: underline the value between parens.
            int open = text.indexOf(QChar('('));
            int close = text.lastIndexOf(QChar(')'));
            if (open >= 0 && close > open) {
                start = open + 1;
                len = close - start;
            }
        }
        if (len > 0)
            setFormat(start, len, fmt);
    }

  private:
    QSet<int> m_error_lines;
};

// Main application window: owns the AppState model, the three-pane layout
// (sidebar / canvas / mini editor), menus, toolbar, and all signal wiring.
// Mini-editor state lives in members (was heap-allocated lambda captures
// when this was all one run_gui function).
class MainWindow : public QMainWindow {
  public:
    MainWindow() {
        {
            QScreen *screen = QGuiApplication::primaryScreen();
            const QRect avail = screen ? screen->availableGeometry() : QRect(0, 0, 1400, 900);
            const int w = std::max(1024, static_cast<int>(avail.width() * 0.85));
            const int h = std::max(720, static_cast<int>(avail.height() * 0.85));
            resize(w, h);
            move(avail.center() - QPoint(w / 2, h / 2));
        }
        m_state = new AppState(this);
        m_dirty_icon = make_dirty_icon();
        buildLayout();
        buildMenusAndToolbar();
        connectEditor();
        connectModelSignals();
        connectTreeSignals();
        // Validation summary: a permanent widget, so timed status messages
        // do not erase it. A click opens the full list.
        m_issues_btn = new QPushButton(this);
        m_issues_btn->setFlat(true);
        m_issues_btn->setCursor(Qt::PointingHandCursor);
        m_issues_btn->setToolTip(QStringLiteral("Show validation issues"));
        m_issues_btn->hide();
        statusBar()->addPermanentWidget(m_issues_btn);
        connect(m_issues_btn, &QPushButton::clicked, this, &MainWindow::onShowValidationIssues);
        statusBar()->showMessage(QStringLiteral("Ready"), 3000);
        update_window_title(this, m_state);
        restoreWindowState();
    }

    // The canvas layer goes away before the canvas. The pins use its wire
    // tool when they are deleted, and the canvas uses the layer when it
    // loses the focus.
    ~MainWindow() override {
        m_canvas->scene()->clear();
        m_canvas->setWireTool(nullptr);
        m_canvas->setCanvasLayer(nullptr);
    }

    // A project file opened from outside the app (Finder double-click).
    void openFromSystem(const QString &path) {
        if (maybeSaveDirty()) {
            openProjectPath(path);
        }
    }

    // Show the window the way the user left it. First run: maximized.
    void showInitial() {
        if (m_has_stored_geometry) {
            show();
        } else {
            showMaximized();
        }
    }

    // Startup: open the project given on the command line. Without one,
    // reopen the most recent project that still exists.
    void openInitialProject(const QString &path) {
        if (!path.isEmpty()) {
            openProjectPath(path);
            return;
        }
        // Finder can deliver a file to open before this runs.
        if (m_state->has_project()) {
            return;
        }
        const QStringList recents = recent_projects();
        if (!recents.isEmpty() && QFileInfo::exists(recents.first())) {
            openProjectPath(recents.first());
        }
    }

  private:
    // --- UI construction ------------------------------------------------

    void buildLayout() {
        m_root_splitter = new QSplitter(Qt::Horizontal, this);

        // Sidebar: instance tree over module library.
        auto *sidebar_splitter = new QSplitter(Qt::Vertical, m_root_splitter);
        sidebar_splitter->setObjectName(QStringLiteral("sidebar"));
        m_sidebar = sidebar_splitter;
        m_tree_model = new QStandardItemModel(this);
        m_tree_view = new QTreeView(sidebar_splitter);
        m_tree_view->setModel(m_tree_model);
        m_tree_view->setHeaderHidden(true);
        m_tree_view->setMinimumWidth(200);
        m_tree_view->setContextMenuPolicy(Qt::CustomContextMenu);
        m_tree_view->setSelectionMode(QAbstractItemView::SingleSelection);

        auto *library_label = new QLabel(QStringLiteral("Library"));
        library_label->setContentsMargins(4, 4, 4, 0);
        auto *library_view = new LibraryView(sidebar_splitter);
        library_view->setObjectName(QStringLiteral("library_view"));
        m_library_view = library_view;
        m_library_model = new QStandardItemModel(this);
        library_view->setModel(m_library_model);
        auto *library_container = new QWidget(sidebar_splitter);
        auto *lib_layout = new QVBoxLayout(library_container);
        lib_layout->setContentsMargins(0, 0, 0, 0);
        lib_layout->setSpacing(0);
        lib_layout->addWidget(library_label);
        lib_layout->addWidget(library_view);

        // The designs of the folder of the open design. A click opens one.
        auto *designs_label = new QLabel(QStringLiteral("Designs"));
        designs_label->setContentsMargins(4, 4, 4, 0);
        m_designs_list = new QListWidget;
        m_designs_list->setObjectName(QStringLiteral("designs_list"));
        m_designs_list->setSelectionMode(QAbstractItemView::NoSelection);
        m_designs_list->setFocusPolicy(Qt::NoFocus);
        m_designs_list->setTextElideMode(Qt::ElideRight);
        auto *designs_container = new QWidget(sidebar_splitter);
        auto *designs_layout = new QVBoxLayout(designs_container);
        designs_layout->setContentsMargins(0, 0, 0, 0);
        designs_layout->setSpacing(0);
        designs_layout->addWidget(designs_label);
        designs_layout->addWidget(m_designs_list);

        sidebar_splitter->addWidget(designs_container);
        sidebar_splitter->addWidget(m_tree_view);
        sidebar_splitter->addWidget(library_container);
        sidebar_splitter->setSizes({120, 480, 200});

        // Canvas.
        auto *scene = new QGraphicsScene(m_root_splitter);
        scene->setSceneRect(-2000, -2000, 4000, 4000);
        auto *canvas = new CanvasView(scene, m_state, m_root_splitter);
        canvas->setMinimumWidth(600);
        m_canvas_layer = std::make_unique<CanvasLayer>(scene, m_state);
        canvas->setWireTool(m_canvas_layer->wireTool());
        canvas->setCanvasLayer(m_canvas_layer.get());
        m_canvas = canvas;
        library_view->setOnActivate([this](const QString &module) {
            if (!m_canvas->placeModuleAtCenter(module)) {
                show_state_error(this, m_state, QStringLiteral("Add Instance"));
            }
        });

        // Mini editor panel: toggle row above the buffer. Toggle flips
        // between per-instance editing (default) and top-level entity
        // editing. Panel stays visible so the Top Level button is always
        // reachable even when nothing is selected.
        m_editor_panel = new QWidget(m_root_splitter);
        auto *editor_panel = m_editor_panel;
        editor_panel->setMinimumWidth(300);
        auto *editor_layout = new QVBoxLayout(editor_panel);
        editor_layout->setContentsMargins(0, 0, 0, 0);
        editor_layout->setSpacing(2);
        m_editor_top_level_btn = new QPushButton(QStringLiteral("Top Level"), editor_panel);
        m_editor_top_level_btn->setCheckable(true);
        m_editor_top_level_btn->setToolTip(
            QStringLiteral("Edit the top-level entity declaration: add/remove ports and generics."));
        editor_layout->addWidget(m_editor_top_level_btn);
        m_editor = new QPlainTextEdit(editor_panel);
        // Stretch factor 1 so the editor absorbs all extra vertical space
        // when visible. The trailing stretch (factor 0) takes over when the
        // editor is hidden — without it, QVBoxLayout would center the lone
        // button.
        editor_layout->addWidget(m_editor, 1);
        editor_layout->addStretch();
        m_editor->hide(); // shown only with a selection or top-level mode
        {
            QFont f(QStringLiteral("Menlo"));
            f.setStyleHint(QFont::Monospace);
            f.setFixedPitch(true);
            m_editor->setFont(f);
            show_as_code(m_editor);
        }

        m_root_splitter->addWidget(sidebar_splitter);
        m_root_splitter->addWidget(canvas);
        m_root_splitter->addWidget(editor_panel);
        m_root_splitter->setSizes({250, 800, 350});
        // Editor panel can be dragged narrow but not collapsed to zero —
        // otherwise the splitter handle disappears. The Editor toolbar
        // toggle restores it forcibly.
        m_root_splitter->setCollapsible(2, false);
        // Canvas-first: the editor panel starts hidden; the toolbar Editor
        // toggle (Ctrl+\) reveals it.
        editor_panel->hide();
        setCentralWidget(m_root_splitter);
    }

    void buildMenusAndToolbar() {
        auto *fileMenu = menuBar()->addMenu(QStringLiteral("&File"));
        auto *newAct = fileMenu->addAction(QStringLiteral("&New..."));
        newAct->setShortcut(QKeySequence::New);
        auto *openAct = fileMenu->addAction(QStringLiteral("&Open..."));
        openAct->setShortcut(QKeySequence::Open);
        m_recent_menu = fileMenu->addMenu(QStringLiteral("Open &Recent"));
        connect(m_recent_menu, &QMenu::aboutToShow, this, &MainWindow::rebuildRecentMenu);
        auto *addSourceAct = fileMenu->addAction(QStringLiteral("&Add HDL Source..."));
        addSourceAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
        auto *addFolderAct = fileMenu->addAction(QStringLiteral("Add HDL &Folder..."));
        auto *reloadAct = fileMenu->addAction(QStringLiteral("&Refresh Library"));
        reloadAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
        auto *copySourcesAct = fileMenu->addAction(QStringLiteral("&Copy Sources to Design Folder"));
        fileMenu->addSeparator();
        auto *saveAct = fileMenu->addAction(QStringLiteral("&Save"));
        saveAct->setShortcut(QKeySequence::Save);
        auto *saveAsAct = fileMenu->addAction(QStringLiteral("Save &As..."));
        saveAsAct->setShortcut(QKeySequence::SaveAs);
        fileMenu->addSeparator();
        auto *generateAct = fileMenu->addAction(QStringLiteral("&Generate HDL"));
        generateAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_G));
        generateAct->setToolTip(QStringLiteral("Write the generated HDL next to the design file"));
        auto *generateAsAct = fileMenu->addAction(QStringLiteral("Generate HDL &As..."));
        generateAsAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_G));
        fileMenu->addSeparator();
        auto *prefsAct = fileMenu->addAction(QStringLiteral("&Preferences..."));
        fileMenu->addSeparator();
        auto *exitAct = fileMenu->addAction(QStringLiteral("E&xit"));
        exitAct->setShortcut(QKeySequence::Quit);

        // Edit menu — operations on the selected instance.
        auto *editMenu = menuBar()->addMenu(QStringLiteral("&Edit"));
        m_undo_act = editMenu->addAction(QStringLiteral("&Undo"));
        m_undo_act->setShortcut(QKeySequence::Undo);
        m_redo_act = editMenu->addAction(QStringLiteral("&Redo"));
        m_redo_act->setShortcut(QKeySequence::Redo);
        editMenu->addSeparator();
        auto *renameInstAct = editMenu->addAction(QStringLiteral("Re&name Instance..."));
        auto *deleteInstAct = editMenu->addAction(QStringLiteral("&Delete Instance"));
        editMenu->addSeparator();
        auto *matchByNameAct = editMenu->addAction(QStringLiteral("&Match Ports by Name"));
        matchByNameAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_M));
        matchByNameAct->setToolTip(
            QStringLiteral("Connect unmapped ports on the selected instance to matching top-level "
                           "ports (same name + direction + type)"));

        // View menu — canvas navigation + diagnostics.
        auto *viewMenu = menuBar()->addMenu(QStringLiteral("&View"));
        auto *zoomFitAct = viewMenu->addAction(QStringLiteral("Zoom to &Fit"));
        zoomFitAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
        auto *optimizeAct = viewMenu->addAction(QStringLiteral("&Optimize Positions"));
        optimizeAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_L));
        optimizeAct->setToolTip(QStringLiteral(
            "Re-place all blocks: drivers left of loads, wire length minimized, runs straightened"));
        auto *issuesAct = viewMenu->addAction(QStringLiteral("Validation &Issues..."));

        // Logic menu: the built-in gates. An entry places its gate at the
        // middle of the canvas.
        auto *logicMenu = menuBar()->addMenu(QStringLiteral("&Logic"));
        add_gate_menus(logicMenu, m_state, [this](const QString &module) {
            if (!m_canvas->placeModuleAtCenter(module)) {
                show_state_error(this, m_state, QStringLiteral("Add Gate"));
            }
        });

        // Toolchain menu — drives the CLI subcommands (check/synth/build/
        // flash) against the saved project via QProcess; output streams into
        // the Tool Output dock. Requires oss-cad-suite on PATH.
        auto *toolMenu = menuBar()->addMenu(QStringLiteral("&Toolchain"));
        auto *checkAct = toolMenu->addAction(QStringLiteral("&Check (elaborate)"));
        checkAct->setToolTip(QStringLiteral("Elaborate the generated HDL with ghdl / verilator"));
        auto *synthAct = toolMenu->addAction(QStringLiteral("&Synth (yosys)"));
        synthAct->setToolTip(QStringLiteral("Generic yosys synthesis + cell stats"));
        toolMenu->addSeparator();
        auto *buildAct = toolMenu->addAction(QStringLiteral("&Build Bitstream"));
        auto *flashAct = toolMenu->addAction(QStringLiteral("&Flash (SRAM)"));
        auto *flashPersistAct = toolMenu->addAction(QStringLiteral("Flash (&Persistent)"));
        auto *chipAct = toolMenu->addAction(QStringLiteral("Chip &View"));
        chipAct->setToolTip(QStringLiteral("Show where the last build placed the design on the device"));
        toolMenu->addSeparator();
        m_select_board_act = toolMenu->addAction(QStringLiteral("Select Boar&d..."));
        m_toolchain_actions = {checkAct, synthAct, buildAct, flashAct, flashPersistAct};
        connect(checkAct, &QAction::triggered, this, [this]() { runTool(QStringLiteral("check"), {}, false); });
        connect(synthAct, &QAction::triggered, this, [this]() { runTool(QStringLiteral("synth"), {}, false); });
        connect(buildAct, &QAction::triggered, this, [this]() { runTool(QStringLiteral("build"), {}, true); });
        connect(flashAct, &QAction::triggered, this, [this]() { runTool(QStringLiteral("flash"), {}, true); });
        connect(flashPersistAct, &QAction::triggered, this,
                [this]() { runTool(QStringLiteral("flash"), {QStringLiteral("--flash")}, true); });
        connect(m_select_board_act, &QAction::triggered, this, [this]() { selectBoard(); });
        connect(chipAct, &QAction::triggered, this, [this]() { showChipView(); });

        // Help menu — the canvas is gesture-heavy; give the gestures a home.
        auto *helpMenu = menuBar()->addMenu(QStringLiteral("&Help"));
        auto *controlsAct = helpMenu->addAction(QStringLiteral("&Canvas Controls"));

        // Toolbar shares QAction pointers with the File menu so shortcuts,
        // enable-state, and icons stay in sync.
        auto *fileToolbar = addToolBar(QStringLiteral("File"));
        fileToolbar->setObjectName(QStringLiteral("FileToolbar"));
        fileToolbar->setMovable(false);
        fileToolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        newAct->setIconText(QStringLiteral("New"));
        openAct->setIconText(QStringLiteral("Open"));
        addSourceAct->setIconText(QStringLiteral("Add HDL"));
        reloadAct->setIconText(QStringLiteral("Refresh"));
        saveAct->setIconText(QStringLiteral("Save"));
        generateAct->setIconText(QStringLiteral("Generate HDL"));
        optimizeAct->setIconText(QStringLiteral("Tidy"));
        fileToolbar->addAction(newAct);
        fileToolbar->addAction(openAct);
        fileToolbar->addAction(addSourceAct);
        fileToolbar->addAction(reloadAct);
        fileToolbar->addSeparator();
        fileToolbar->addAction(saveAct);
        fileToolbar->addAction(generateAct);
        fileToolbar->addSeparator();
        fileToolbar->addAction(optimizeAct);

        // Toggle the left sidebar. A sidebar that was dragged to nothing
        // comes back at its default width.
        m_show_sidebar_act = new QAction(QStringLiteral("Sidebar"), this);
        m_show_sidebar_act->setCheckable(true);
        m_show_sidebar_act->setChecked(true);
        m_show_sidebar_act->setToolTip(QStringLiteral("Show/hide the left sidebar (%1)")
                                           .arg(QKeySequence(Qt::CTRL | Qt::Key_B).toString(QKeySequence::NativeText)));
        m_show_sidebar_act->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_B));
        connect(m_show_sidebar_act, &QAction::toggled, this, [this](bool on) {
            m_sidebar->setVisible(on);
            QList<int> sizes = m_root_splitter->sizes();
            if (on && sizes[0] == 0) {
                sizes[0] = 250;
                sizes[1] -= 250;
                m_root_splitter->setSizes(sizes);
            }
        });

        // Toggle the editor panel (starts hidden); showing also restores a
        // sane width if the user previously dragged it narrow.
        auto *showEditorAct = new QAction(QStringLiteral("Editor"), this);
        m_show_editor_act = showEditorAct;
        showEditorAct->setCheckable(true);
        showEditorAct->setToolTip(QStringLiteral("Show/hide the editor on the right (%1)")
                                      .arg(QKeySequence(QStringLiteral("Ctrl+\\")).toString(QKeySequence::NativeText)));
        showEditorAct->setShortcut(QKeySequence(QStringLiteral("Ctrl+\\")));
        fileToolbar->addSeparator();
        fileToolbar->addAction(m_show_sidebar_act);
        fileToolbar->addAction(showEditorAct);
        viewMenu->addSeparator();
        viewMenu->addAction(m_show_sidebar_act);
        viewMenu->addAction(showEditorAct);

        connect(newAct, &QAction::triggered, this, &MainWindow::onNewProject);
        connect(openAct, &QAction::triggered, this, &MainWindow::onOpenProject);
        connect(addSourceAct, &QAction::triggered, this, &MainWindow::onAddSource);
        connect(addFolderAct, &QAction::triggered, this, &MainWindow::onAddFolder);
        connect(saveAct, &QAction::triggered, this, &MainWindow::onSaveProject);
        connect(saveAsAct, &QAction::triggered, this, [this]() {
            if (flushEditor(QStringLiteral("Save Design")))
                saveAsProject();
        });
        connect(generateAct, &QAction::triggered, this, [this]() { onGenerate(false); });
        connect(generateAsAct, &QAction::triggered, this, [this]() { onGenerate(true); });
        connect(reloadAct, &QAction::triggered, this, &MainWindow::onReloadLibrary);
        connect(copySourcesAct, &QAction::triggered, this, &MainWindow::onCopySources);
        connect(prefsAct, &QAction::triggered, this, [this]() { prompt_preferences(this); });
        // close() (not qApp->quit()) so closeEvent can catch unsaved changes.
        connect(exitAct, &QAction::triggered, this, &MainWindow::close);
        connect(matchByNameAct, &QAction::triggered, this, &MainWindow::onMatchByName);
        connect(renameInstAct, &QAction::triggered, this, &MainWindow::onRenameSelected);
        connect(deleteInstAct, &QAction::triggered, this, &MainWindow::onDeleteSelected);
        connect(showEditorAct, &QAction::toggled, this, [this](bool on) {
            if (on) {
                m_editor_panel->show();
                showEditorPanel();
            } else {
                m_editor_panel->hide();
            }
        });
        connect(zoomFitAct, &QAction::triggered, this, [this]() {
            if (m_canvas)
                m_canvas->zoomToFit();
        });
        connect(optimizeAct, &QAction::triggered, this, [this]() {
            if (m_canvas_layer) {
                m_canvas_layer->optimizeLayout();
                if (m_canvas)
                    m_canvas->zoomToFit();
            }
        });
        connect(issuesAct, &QAction::triggered, this, &MainWindow::onShowValidationIssues);
        connect(controlsAct, &QAction::triggered, this, &MainWindow::onShowCanvasControls);
        // Typed text is the last edit, so Undo takes it back first. Without
        // the commit, the next commit of that text would bring back the
        // connections that Undo removed.
        connect(m_undo_act, &QAction::triggered, this, [this]() {
            commitEditor();
            if (m_state->undo()) {
                statusBar()->showMessage(QStringLiteral("Undo"), 1500);
            }
        });
        connect(m_redo_act, &QAction::triggered, this, [this]() {
            commitEditor();
            if (m_state->redo()) {
                statusBar()->showMessage(QStringLiteral("Redo"), 1500);
            }
        });
    }

    void connectEditor() {
        // Inline syntax highlighter — red squiggles on bad RHS lines,
        // recomputed on a 300 ms idle debounce.
        m_highlighter = new MiniEditorHighlighter(m_editor->document());

        // RHS / dot-completer. Popup driven manually since QPlainTextEdit
        // doesn't auto-attach to QCompleter the way QLineEdit does.
        m_completer_model = new QStringListModel(m_editor);
        m_completer = new QCompleter(m_completer_model, m_editor);
        m_completer->setWidget(m_editor);
        m_completer->setCompletionMode(QCompleter::PopupCompletion);
        m_completer->setCaseSensitivity(Qt::CaseInsensitive);
        m_completer->popup()->installEventFilter(new TabAcceptFilter(m_completer, m_editor));

        m_parse_timer = new QTimer(m_editor);
        m_parse_timer->setSingleShot(true);
        m_parse_timer->setInterval(300);

        // Toggle: enter top-level mode → deselect any instance and load the
        // top-level entity buffer. Exit → repopulate from the still-selected
        // instance (or hide the editor if none).
        connect(m_editor_top_level_btn, &QPushButton::toggled, this, [this](bool checked) {
            leaveEditor(); // flush in-flight edit before swapping
            m_top_level_mode = checked;
            if (checked) {
                m_state->set_selected_instance(QString());
                m_editor_inst.clear();
            }
            repopulateEditor();
        });

        // textChanged just restarts the debounce timer; all real work waits
        // for idle.
        connect(m_editor, &QPlainTextEdit::textChanged, this, [this]() {
            if (m_editor_suppressing)
                return;
            m_editor_editing = true;
            m_parse_timer->start();
        });

        connect(m_parse_timer, &QTimer::timeout, this, &MainWindow::onParseTimeout);

        connect(m_completer, QOverload<const QString &>::of(&QCompleter::activated), this,
                [this](const QString &text) {
                    QTextCursor c = m_editor->textCursor();
                    int n = m_completer->completionPrefix().length();
                    if (n > 0) {
                        c.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, n);
                    }
                    c.insertText(text);
                    m_editor->setTextCursor(c);
                });

        // Focus-out → commit.
        m_editor->installEventFilter(new FocusOutFilter([this]() { commitEditor(); }, m_editor));

        // Ctrl+Return also commits.
        auto *commit_sc = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), m_editor);
        commit_sc->setContext(Qt::WidgetWithChildrenShortcut);
        connect(commit_sc, &QShortcut::activated, this, &MainWindow::commitEditor);
    }

    void connectModelSignals() {
        // Title + validation reactive.
        connect(m_state, &AppState::project_nameChanged, this,
                [this]() { update_window_title(this, m_state); });
        connect(m_state, &AppState::dirtyChanged, this, [this]() { update_window_title(this, m_state); });
        // Board selection is per project path — refresh the menu label when
        // the loaded project changes.
        connect(m_state, &AppState::project_loaded, this, [this]() {
            const QString board = boardForProject();
            if (board.isEmpty()) {
                m_select_board_act->setText(QStringLiteral("Select Boar&d..."));
            } else {
                updateBoardActionText(board);
            }
        });
        connect(m_state, &AppState::validation_changed, this, [this]() {
            int errs = m_state->validation_error_count();
            int warns = m_state->validation_warning_count();
            if (errs == 0 && warns == 0) {
                m_issues_btn->setText(QStringLiteral("No issues"));
                m_issues_btn->setStyleSheet(QStringLiteral("border: 0; color: #9aa0aa;"));
            } else {
                m_issues_btn->setText(QStringLiteral("%1 error(s), %2 warning(s)").arg(errs).arg(warns));
                m_issues_btn->setStyleSheet(errs > 0 ? QStringLiteral("border: 0; color: #e8483c;")
                                                     : QStringLiteral("border: 0; color: #ffb300;"));
            }
            m_issues_btn->setVisible(m_state->has_project());
            // Pin issue rings paint from the freshly rebuilt pin_issues map.
            if (m_canvas && m_canvas->scene())
                m_canvas->scene()->update();
        });

        // Each method that can change the undo history sends
        // history_changed. The history is final only when that method
        // returns, so the connection is queued: the refresh runs from the
        // event loop, after the change is complete.
        refreshUndoActions();
        connect(m_state, &AppState::history_changed, this, &MainWindow::refreshUndoActions,
                Qt::QueuedConnection);

        // Recovery file. Only a save of the user changes the project file.
        // history_changed comes with each change, so it starts the timer;
        // autosave() writes nothing when the project has no new change.
        m_autosave_timer = new QTimer(this);
        m_autosave_timer->setObjectName(QStringLiteral("autosave_timer"));
        m_autosave_timer->setSingleShot(true);
        m_autosave_timer->setInterval(kAutosaveDelayMs);
        connect(m_autosave_timer, &QTimer::timeout, this, [this]() {
            if (!m_state->autosave() && m_state->getDirty() && m_state->recovery_path().isEmpty()) {
                // The write failed (a directory with no write permission).
                statusBar()->showMessage(
                    QStringLiteral("Recovery file not written: %1").arg(m_state->last_error()), 6000);
            }
        });
        connect(m_state, &AppState::history_changed, this, [this]() {
            if (!m_autosave_timer->isActive())
                m_autosave_timer->start();
        });

        // Sidebar + canvas reactive.
        connect(m_state, &AppState::project_loaded, this, [this]() {
            refreshSidebar();
            m_canvas_layer->rebuild(m_opening);
            // Grid migration: saves from older column-pitch values land
            // off-grid and misroute wires. No-op when already on grid.
            m_canvas_layer->settleAll();
            m_canvas_layer->restoreOpenBundles();
        });
        // The module of an instance changed on the disk, so its block has
        // old pins. refresh_canvas() sends groups_changed, which builds the
        // canvas again in place. The connection is queued: the signal can
        // come while a handler of a scene item runs, and the rebuild
        // deletes the items.
        connect(m_state, &AppState::modules_changed, this, [this]() { m_state->refresh_canvas(); },
                Qt::QueuedConnection);
        // Group create/collapse/expand changes the visible block set — full
        // canvas rebuild from the view model. Keep the viewport where it
        // was, and settle the result: restored members can land off-grid
        // (older saves) or inside neighbors.
        connect(m_state, &AppState::groups_changed, this, [this]() {
            QPointF center;
            if (m_canvas)
                center = m_canvas->mapToScene(m_canvas->viewport()->rect().center());
            refreshSidebar();
            m_canvas_layer->rebuild();
            m_canvas_layer->settleAll();
            m_canvas_layer->restoreOpenBundles();
            if (m_canvas)
                m_canvas->centerOn(center);
        });
        connect(m_state, &AppState::instance_added, this, [this](const QString &name) {
            refreshSidebar();
            m_canvas_layer->onInstanceAdded(name);
        });
        connect(m_state, &AppState::instance_removed, this, [this](const QString &name) {
            refreshSidebar();
            m_canvas_layer->onInstanceRemoved(name);
        });
        connect(m_state, &AppState::instance_moved, this,
                [this](const QString &name, double x, double y) { m_canvas_layer->onInstanceMoved(name, x, y); });
        connect(m_state, &AppState::port_map_changed, this,
                [this](const QString &inst, const QString &) { m_canvas_layer->onPortMapChanged(inst); });
        connect(m_state, &AppState::port_map_changed_bulk, this,
                [this]() { m_canvas_layer->onPortMapChangedBulk(); });
        // Aliases only rename/recolor nets — wires, not pin layout.
        connect(m_state, &AppState::alias_changed, this,
                [this](const QString &) { m_canvas_layer->rebuildWires(); });
        connect(m_state, &AppState::library_changed, this, &MainWindow::refreshSidebar);

        // The list of designs changes with the folder, and its mark for the
        // open design changes with each open. Queued: an open can come from
        // a click in this list, and the list must not change in that click.
        connect(m_state, &AppState::designs_changed, this, &MainWindow::refreshDesigns, Qt::QueuedConnection);
        connect(m_state, &AppState::project_loaded, this, &MainWindow::refreshDesigns, Qt::QueuedConnection);
        connect(m_designs_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
            const QString path = item->data(Qt::UserRole).toString();
            if (QFileInfo(path) == QFileInfo(m_state->current_project_path())) {
                return;
            }
            // A switch is an open: the same question about changes that are
            // not saved. It starts after the click is complete.
            QTimer::singleShot(0, this, [this, path]() {
                if (maybeSaveDirty()) {
                    openProjectPath(path);
                }
            });
        });

        // Module re-parse: watch every library path and auto-reload when the
        // underlying file changes. The reload drops stale port_map entries
        // and flags affected instances dirty; the user reviews and either
        // reconnects or clears the dirty flag.
        m_fs_watcher = new QFileSystemWatcher(this);
        connect(m_state, &AppState::library_changed, this, &MainWindow::refreshWatcher);
        connect(m_state, &AppState::project_loaded, this, &MainWindow::refreshWatcher);
        // Another project has another placement.
        connect(m_state, &AppState::project_loaded, this, [this]() {
            if (m_chip_dock && m_chip_dock->isVisible())
                loadChipView();
        });
        connect(m_fs_watcher, &QFileSystemWatcher::fileChanged, this, [this](const QString &path) {
            // Some editors rename-swap to save — re-add the path after a
            // brief delay in case the watcher lost it.
            QTimer::singleShot(50, this, [this]() {
                m_state->reload_library();
                refreshWatcher();
            });
            statusBar()->showMessage(
                QStringLiteral("Source changed: %1 — reloading").arg(QFileInfo(path).fileName()), 3000);
        });

        connect(m_state, &AppState::selection_changed, this, &MainWindow::onSelectionChanged);

        // Mini-editor refresh on model changes — only when not being
        // actively edited; once the user is typing we wait for focus-out.
        auto editor_model_changed = [this]() {
            if (m_editor_editing)
                return;
            repopulateEditor();
        };
        connect(m_state, &AppState::port_map_changed, this,
                [editor_model_changed](const QString &, const QString &) { editor_model_changed(); });
        connect(m_state, &AppState::port_map_changed_bulk, this, editor_model_changed);
        // project_loaded also comes with undo, redo and a new top-level port.
        // The editor then stays on its instance, and text that is not in the
        // design yet stays in the editor.
        connect(m_state, &AppState::project_loaded, this, [this]() {
            if (m_opening) {
                m_drafts.clear();
                m_editor_editing = false;
                m_editor_inst.clear();
                repopulateEditor();
                return;
            }
            const bool has_owner =
                m_top_level_mode ||
                (!m_editor_inst.isEmpty() && find_instance_index(m_state, m_editor_inst) >= 0);
            if (m_editor_editing && has_owner)
                return;
            const QString selected = m_state->selected_instance();
            m_editor_inst = find_instance_index(m_state, selected) >= 0 ? selected : QString();
            repopulateEditor();
        });
    }

    void connectTreeSignals() {
        // Single-click → set selection via AppState.
        connect(m_tree_view, &QTreeView::clicked, this, [this](const QModelIndex &index) {
            QString name = index.data(Qt::UserRole).toString();
            if (name.isEmpty()) {
                return;
            }
            m_state->set_selected_instance(name);
        });

        // Double-click → goto source.
        connect(m_tree_view, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
            QString inst_name = index.data(Qt::UserRole).toString();
            if (inst_name.isEmpty()) {
                return;
            }
            int idx = find_instance_index(m_state, inst_name);
            if (idx < 0) {
                return;
            }
            QString src = m_state->instance_source_path(idx);
            launch_goto_source(this, src);
        });

        connect(m_tree_view, &QTreeView::customContextMenuRequested, this, &MainWindow::onTreeContextMenu);
    }

    // --- Mini editor ------------------------------------------------------

    // The key of the open buffer in m_drafts. The `:` keeps the top level
    // apart from each instance name.
    QString editorKey() const { return m_top_level_mode ? QStringLiteral("top:") : m_editor_inst; }

    void repopulateEditor() {
        m_editor_suppressing = true;
        const auto draft = m_drafts.constFind(editorKey());
        const bool has_draft = draft != m_drafts.constEnd();
        if (has_draft) {
            m_editor->setPlainText(*draft);
            m_editor->show();
        } else if (m_top_level_mode) {
            m_editor->setPlainText(m_state->top_level_buffer());
            m_editor->show();
        } else if (m_editor_inst.isEmpty()) {
            m_editor->clear();
            m_editor->hide();
        } else {
            m_editor->setPlainText(m_state->instance_buffer(m_editor_inst));
            m_editor->show();
        }
        m_editor_suppressing = false;
        // A draft is still text that is not in the design.
        m_editor_editing = has_draft;
        m_highlighter->setErrorLines(has_draft && !m_top_level_mode ? editorErrorLines() : QSet<int>());
        m_completer->popup()->hide();
        m_parse_timer->stop();
    }

    // The lines of the instance buffer that do not parse.
    QSet<int> editorErrorLines() {
        const FfiEditorIssues issues = m_state->check_instance_buffer(m_editor->toPlainText());
        QSet<int> lines;
        for (int line : issues.lines)
            lines.insert(line);
        return lines;
    }

    // Commit the buffer before the editor shows another one. Text that the
    // model refuses stays as a draft, and comes back with its buffer.
    void leaveEditor() {
        if (commitEditor())
            return;
        m_drafts.insert(editorKey(), m_editor->toPlainText());
        m_editor_editing = false;
    }

    // Put the typed text into the design before an action that uses the
    // design. When the model refuses some text, ask. Returns true to
    // continue without that text, false to go back to it.
    bool flushEditor(const QString &title) {
        leaveEditor();
        // The text is still in the editor, so it is still being edited.
        m_editor_editing = m_drafts.contains(editorKey());
        QString key;
        for (auto it = m_drafts.constBegin(); it != m_drafts.constEnd(); ++it) {
            // An instance that is gone needs no text.
            if (it.key() == QStringLiteral("top:") || find_instance_index(m_state, it.key()) >= 0) {
                key = it.key();
                break;
            }
        }
        if (key.isEmpty())
            return true;
        const bool top = key == QStringLiteral("top:");
        QMessageBox box(QMessageBox::Warning, title,
                        QStringLiteral("The text of %1 in the editor has an error, so it is not in the design.")
                            .arg(top ? QStringLiteral("the top level") : QStringLiteral("\"%1\"").arg(key)),
                        QMessageBox::NoButton, this);
        QPushButton *back = box.addButton(QStringLiteral("Go Back"), QMessageBox::RejectRole);
        QPushButton *go_on = box.addButton(QStringLiteral("Continue Without It"), QMessageBox::AcceptRole);
        box.setDefaultButton(back);
        box.setEscapeButton(back);
        box.exec();
        if (box.clickedButton() == go_on)
            return true;
        m_show_editor_act->setChecked(true);
        if (top)
            m_editor_top_level_btn->setChecked(true);
        else
            m_state->set_selected_instance(key);
        m_editor->setFocus();
        return false;
    }

    // Returns false when the model refused the text. The text then stays in
    // the editor.
    bool commitEditor() {
        if (!m_editor_editing)
            return true; // nothing to commit
        const QString key = editorKey();
        if (m_top_level_mode) {
            if (!m_state->commit_top_level_buffer(m_editor->toPlainText())) {
                QString err = m_state->last_error();
                statusBar()->showMessage(
                    QStringLiteral("Top-level: %1").arg(err.isEmpty() ? QStringLiteral("commit refused") : err),
                    5000);
                return false;
            }
            m_editor_editing = false;
            m_drafts.remove(key);
            statusBar()->showMessage(QStringLiteral("Top-level entity updated"), 2000);
            return true;
        }
        if (m_editor_inst.isEmpty())
            return true;
        FfiEditorIssues issues = m_state->commit_instance_buffer(m_editor_inst, m_editor->toPlainText());
        if (!issues.messages.empty()) {
            // Refuse silently: squiggles + status bar already told the user.
            // Editor stays as-is; user fixes and retries.
            statusBar()->showMessage(QStringLiteral("Mini editor: %1 parse error(s) — fix to commit")
                                         .arg(static_cast<int>(issues.messages.size())),
                                     4000);
            return false;
        }
        // Don't re-render: that would jump the cursor and clobber the user's
        // formatting. Just mark the buffer clean. Column normalization will
        // happen the next time selection_changed switches away.
        m_editor_editing = false;
        m_drafts.remove(key);
        statusBar()->showMessage(QStringLiteral("Mini editor changes applied"), 2000);
        return true;
    }

    void onParseTimeout() {
        if (m_top_level_mode) {
            // Top-level grammar isn't checked live; commit-time errors land
            // in the status bar instead of inline squiggles.
            m_highlighter->setErrorLines({});
            m_completer->popup()->hide();
            return;
        }
        const QSet<int> err_lines = editorErrorLines();
        m_highlighter->setErrorLines(err_lines);
        if (err_lines.isEmpty()) {
            statusBar()->clearMessage();
        } else {
            statusBar()->showMessage(QStringLiteral("Mini editor: %1 parse error(s)")
                                         .arg(static_cast<int>(err_lines.size())));
        }

        // Completer popup based on cursor context.
        QTextCursor cur = m_editor->textCursor();
        QString line = cur.block().text();
        int pos_in_block = cur.positionInBlock();
        QString before = line.left(pos_in_block);
        const std::string before_utf8 = before.toStdString();
        FfiCompletionContext ctx = completion_context_ffi(before_utf8);

        if (ctx.kind == 0) {
            m_completer->popup()->hide();
            return;
        }

        auto to_qstring = [](const rust::String &r) {
            return QString::fromUtf8(r.data(), static_cast<int>(r.size()));
        };
        rust::Vec<rust::String> cands =
            (ctx.kind == 2) ? m_state->editor_port_candidates(to_qstring(ctx.instance))
                            : m_state->editor_rhs_candidates(m_editor_inst);
        QStringList items;
        items.reserve(static_cast<int>(cands.size()));
        for (const rust::String &c : cands)
            items << to_qstring(c);
        m_completer_model->setStringList(items);
        m_completer->setCompletionPrefix(to_qstring(ctx.prefix));
        if (m_completer->completionCount() == 0) {
            m_completer->popup()->hide();
            return;
        }
        m_completer->popup()->setCurrentIndex(m_completer->completionModel()->index(0, 0));
        QRect rect = m_editor->cursorRect();
        rect.setWidth(m_completer->popup()->sizeHintForColumn(0) +
                      m_completer->popup()->verticalScrollBar()->sizeHint().width());
        m_completer->complete(rect);
    }

    // --- Window layout persistence --------------------------------------------

    void saveWindowState() {
        AppSettings settings;
        settings.setValue(QStringLiteral("window/geometry"), saveGeometry());
        settings.setValue(QStringLiteral("window/splitter"), m_root_splitter->saveState());
        settings.setValue(QStringLiteral("window/editor_visible"), m_show_editor_act->isChecked());
        settings.setValue(QStringLiteral("window/sidebar_visible"), m_show_sidebar_act->isChecked());
    }

    void restoreWindowState() {
        AppSettings settings;
        const QByteArray geometry = settings.value(QStringLiteral("window/geometry")).toByteArray();
        m_has_stored_geometry = !geometry.isEmpty() && restoreGeometry(geometry);
        // The toggle resets the splitter to its default shares, so restore
        // the stored splitter sizes after it.
        m_show_editor_act->setChecked(settings.value(QStringLiteral("window/editor_visible"), false).toBool());
        const QByteArray splitter = settings.value(QStringLiteral("window/splitter")).toByteArray();
        if (!splitter.isEmpty()) {
            m_root_splitter->restoreState(splitter);
        }
        m_show_sidebar_act->setChecked(settings.value(QStringLiteral("window/sidebar_visible"), true).toBool());
    }

    // --- Reactive helpers ---------------------------------------------------

    void refreshDesigns() {
        m_designs_list->clear();
        const QFileInfo open(m_state->current_project_path());
        const int count = m_state->design_count();
        for (int i = 0; i < count; ++i) {
            const QString path = m_state->design_path(i);
            // The note says why the open design cannot place this one.
            // For the open design itself only "not generated" has a use: it
            // is not a module for the other designs yet.
            const bool is_open = QFileInfo(path) == open;
            QString note = m_state->design_note(i);
            if (is_open && note != QStringLiteral("not generated")) {
                note.clear();
            }
            const QString name = QFileInfo(path).completeBaseName();
            auto *item = new QListWidgetItem(
                note.isEmpty() ? name : QStringLiteral("%1 (%2)").arg(name, note), m_designs_list);
            item->setData(Qt::UserRole, path);
            item->setToolTip(path);
            if (is_open) {
                QFont font = item->font();
                font.setBold(true);
                item->setFont(font);
            }
        }
        // The library list offers the designs that can be placed.
        refreshLibraryList();
    }

    void refreshLibraryList() {
        const QString current = m_library_view->currentIndex().data(Qt::UserRole).toString();
        const int scroll = m_library_view->verticalScrollBar()->value();
        rebuild_library_model(m_library_model, m_state);
        if (!current.isEmpty()) {
            const auto hits = m_library_model->match(m_library_model->index(0, 0), Qt::UserRole, current, 1,
                                                     Qt::MatchExactly);
            if (!hits.isEmpty())
                m_library_view->setCurrentIndex(hits.first());
        }
        m_library_view->doItemsLayout();
        m_library_view->verticalScrollBar()->setValue(scroll);
    }

    // The row of the design and the row of each instance. The name of the
    // design row is empty (Qt::UserRole).
    void eachTreeRow(const std::function<void(const QModelIndex &)> &visit) {
        const QModelIndex root = m_tree_model->index(0, 0);
        if (!root.isValid())
            return;
        visit(root);
        for (int row = 0; row < m_tree_model->rowCount(root); ++row)
            visit(m_tree_model->index(row, 0, root));
    }

    void refreshSidebar() {
        // Each change of the design comes here. The models are made again, so
        // keep what the user sees: the folded rows, the current row and the
        // place of the scroll bars.
        QSet<QString> folded;
        eachTreeRow([&](const QModelIndex &index) {
            if (m_tree_model->hasChildren(index) && !m_tree_view->isExpanded(index))
                folded.insert(index.data(Qt::UserRole).toString());
        });
        const QString current = m_tree_view->currentIndex().data(Qt::UserRole).toString();
        const int tree_scroll = m_tree_view->verticalScrollBar()->value();

        rebuild_tree_model(m_tree_model, m_state, m_dirty_icon);
        refreshLibraryList();
        m_tree_view->expandAll();
        // First the current row, because the tree unfolds the rows above it.
        eachTreeRow([&](const QModelIndex &index) {
            if (!current.isEmpty() && index.data(Qt::UserRole).toString() == current)
                m_tree_view->setCurrentIndex(index);
        });
        eachTreeRow([&](const QModelIndex &index) {
            if (folded.contains(index.data(Qt::UserRole).toString()))
                m_tree_view->collapse(index);
        });
        // The scroll bar has its new range only after the layout.
        m_tree_view->doItemsLayout();
        m_tree_view->verticalScrollBar()->setValue(tree_scroll);
        // The empty-canvas hint depends on project, library and instances.
        if (m_canvas)
            m_canvas->viewport()->update();
    }

    void refreshUndoActions() {
        m_undo_act->setEnabled(m_state->can_undo());
        m_redo_act->setEnabled(m_state->can_redo());
    }

    void refreshWatcher() {
        if (!m_fs_watcher->files().isEmpty()) {
            m_fs_watcher->removePaths(m_fs_watcher->files());
        }
        int n = m_state->library_path_count();
        QStringList existing;
        for (int i = 0; i < n; ++i) {
            QString p = m_state->library_path(i);
            if (QFileInfo::exists(p))
                existing << p;
        }
        if (!existing.isEmpty())
            m_fs_watcher->addPaths(existing);
    }

    void onSelectionChanged(const QString &name) {
        if (m_chip_view)
            m_chip_view->highlight(name);
        // Commit any outgoing edit against the previous instance before
        // switching so the user doesn't lose work.
        leaveEditor();
        // Selecting an instance kicks the editor out of top-level mode.
        if (!name.isEmpty() && m_top_level_mode) {
            m_top_level_mode = false;
            QSignalBlocker b(m_editor_top_level_btn);
            m_editor_top_level_btn->setChecked(false);
        }
        m_canvas_layer->refreshSelectionHighlight();
        m_editor_inst = name;
        repopulateEditor();
        // Sync sidebar tree row.
        for (int row = 0; row < m_tree_model->rowCount(); ++row) {
            auto *root_item = m_tree_model->item(row);
            for (int c = 0; c < root_item->rowCount(); ++c) {
                auto *child = root_item->child(c);
                if (child->data(Qt::UserRole).toString() == name) {
                    m_tree_view->setCurrentIndex(child->index());
                    return;
                }
            }
        }
    }

    void onTreeContextMenu(const QPoint &pos) {
        QModelIndex idx = m_tree_view->indexAt(pos);
        if (!idx.isValid()) {
            return;
        }
        QString inst_name = idx.data(Qt::UserRole).toString();
        if (inst_name.isEmpty()) {
            return;
        }
        QMenu menu(m_tree_view);
        QAction *renameAct = menu.addAction(QStringLiteral("Rename..."));
        QAction *deleteAct = menu.addAction(QStringLiteral("Delete"));
        QAction *chosen = menu.exec(m_tree_view->viewport()->mapToGlobal(pos));
        if (chosen == renameAct) {
            promptRenameInstance(inst_name);
        } else if (chosen == deleteAct) {
            promptDeleteInstance(inst_name);
        }
    }

    void promptRenameInstance(const QString &inst_name) {
        bool ok = false;
        QString new_name = QInputDialog::getText(this, QStringLiteral("Rename Instance"),
                                                 QStringLiteral("New name:"), QLineEdit::Normal, inst_name, &ok);
        if (!ok || new_name.trimmed().isEmpty() || new_name == inst_name) {
            return;
        }
        leaveEditor();
        if (!m_state->rename_instance(inst_name, new_name.trimmed())) {
            show_state_error(this, m_state, QStringLiteral("Rename"));
        } else if (m_drafts.contains(inst_name)) {
            m_drafts.insert(new_name.trimmed(), m_drafts.take(inst_name));
        }
        repopulateEditor();
    }

    void promptDeleteInstance(const QString &inst_name) {
        // No confirmation: the Delete key on the canvas asks for none, and
        // Undo restores the instance with its connections.
        if (!m_state->remove_instance(inst_name)) {
            show_state_error(this, m_state, QStringLiteral("Delete"));
            return;
        }
        statusBar()->showMessage(
            QStringLiteral("Deleted %1 \u2014 %2 to undo")
                .arg(inst_name, QKeySequence(QKeySequence::Undo).toString(QKeySequence::NativeText)),
            5000);
    }

    // Edit-menu variants act on the current selection.
    void onRenameSelected() {
        QString sel = m_state->selected_instance();
        if (sel.isEmpty()) {
            statusBar()->showMessage(QStringLiteral("Rename: select an instance first"), 3000);
            return;
        }
        promptRenameInstance(sel);
    }

    void onDeleteSelected() {
        QString sel = m_state->selected_instance();
        if (sel.isEmpty()) {
            statusBar()->showMessage(QStringLiteral("Delete: select an instance first"), 3000);
            return;
        }
        promptDeleteInstance(sel);
    }

    // --- File / project actions ---------------------------------------------

    /// Offer to save unsaved changes before a project-discarding action.
    /// Returns true to proceed, false if the user cancelled (or a chosen
    /// save failed).
    bool maybeSaveDirty() {
        if (!flushEditor(QStringLiteral("Unsaved Changes"))) {
            return false;
        }
        if (!m_state->has_project() || !m_state->getDirty()) {
            return true;
        }
        auto btn = QMessageBox::warning(
            this, QStringLiteral("Unsaved Changes"),
            QStringLiteral("Design \"%1\" has unsaved changes.").arg(m_state->getProject_name()),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
        if (btn == QMessageBox::Cancel) {
            return false;
        }
        if (btn == QMessageBox::Discard) {
            // The user gave up the changes: the recovery file must not
            // offer them again.
            m_state->discard_recovery();
            return true;
        }
        // Save: fall back to Save As when there's no path yet (or save failed).
        return m_state->save_project() || saveAsProject();
    }

    void onNewProject() {
        if (!maybeSaveDirty()) {
            return;
        }
        QString name;
        // Designs of one folder can use each other only in one language.
        int lang = std::max(0, m_state->project_language());
        if (!prompt_new_project(this, name, lang)) {
            return;
        }
        // A project always has a file from the start: relative source paths,
        // the Toolchain menu and Generate HDL all need its location. With a
        // design open, the new design goes into the folder of that design,
        // where the two can use each other; no dialog asks for a place.
        QString path;
        const QString open_design = m_state->current_project_path();
        if (!open_design.isEmpty()) {
            path = QFileInfo(open_design).absoluteDir().filePath(name + QStringLiteral(".hdlc"));
        } else {
            path = QFileDialog::getSaveFileName(
                this, QStringLiteral("Save New Design"),
                QDir(default_open_dir()).filePath(name + QStringLiteral(".hdlc")),
                QStringLiteral("HDL Compose Designs (*.hdlc)"));
            if (path.isEmpty()) {
                return;
            }
            if (!path.endsWith(QStringLiteral(".hdlc"), Qt::CaseInsensitive)) {
                path += QStringLiteral(".hdlc");
            }
        }
        // The open design stays when the new one is refused.
        m_opening = true;
        const bool created = m_state->new_project_at(path, lang);
        m_opening = false;
        if (!created) {
            show_state_error(this, m_state, QStringLiteral("New Design"));
            return;
        }
        add_recent_project(path);
        statusBar()->showMessage(QStringLiteral("Created %1").arg(path), 3000);
    }

    void openProjectPath(const QString &path) {
        m_opening = true;
        const bool opened = m_state->open_project(path);
        m_opening = false;
        if (!opened) {
            show_state_error(this, m_state, QStringLiteral("Open Design"));
            return;
        }
        add_recent_project(path);
        // A freshly opened design can lie outside the default viewport. The
        // fit comes before the question about a recovery file, so that the
        // design shows behind the question.
        if (m_canvas)
            m_canvas->zoomToFit();
        // Recovered changes can have a different extent.
        if (offerRecovery() && m_canvas)
            m_canvas->zoomToFit();
        statusBar()->showMessage(QStringLiteral("Opened %1").arg(path), 3000);
    }

    // A save and a discard remove the recovery file. So when the file is
    // there after an open, the program stopped with changes that were not
    // saved. Only a click on Discard removes the file; a box that the user
    // closes in another way keeps it for the next open. Returns true when
    // the design has the recovered changes.
    bool offerRecovery() {
        const QString recovery = m_state->recovery_path();
        if (recovery.isEmpty()) {
            return false;
        }
        QMessageBox box(QMessageBox::Question, QStringLiteral("Recover Unsaved Changes"),
                        QStringLiteral("Design \"%1\" was not closed correctly.")
                            .arg(m_state->getProject_name()),
                        QMessageBox::NoButton, this);
        box.setInformativeText(
            QStringLiteral("A recovery file from %1 has changes that were not saved. Recover them?")
                .arg(QFileInfo(recovery).lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm"))));
        QPushButton *recover = box.addButton(QStringLiteral("Recover"), QMessageBox::AcceptRole);
        QPushButton *discard = box.addButton(QStringLiteral("Discard"), QMessageBox::DestructiveRole);
        box.setDefaultButton(recover);
        box.exec();
        if (box.clickedButton() == recover) {
            if (m_state->recover()) {
                statusBar()->showMessage(QStringLiteral("Recovered the changes; save to keep them"), 6000);
                return true;
            }
            show_state_error(this, m_state, QStringLiteral("Recover Unsaved Changes"));
        } else if (box.clickedButton() == discard) {
            m_state->discard_recovery();
        }
        return false;
    }

    void onOpenProject() {
        if (!maybeSaveDirty()) {
            return;
        }
        QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Open Design"), dialog_start_dir(m_state),
                                                    QStringLiteral("HDL Compose Designs (*.hdlc)"));
        if (path.isEmpty()) {
            return;
        }
        openProjectPath(path);
    }

    void rebuildRecentMenu() {
        m_recent_menu->clear();
        const QStringList recents = recent_projects();
        for (const QString &p : recents) {
            QAction *act = m_recent_menu->addAction(p);
            connect(act, &QAction::triggered, this, [this, p]() {
                if (maybeSaveDirty()) {
                    openProjectPath(p);
                }
            });
        }
        if (recents.isEmpty()) {
            m_recent_menu->addAction(QStringLiteral("(empty)"))->setEnabled(false);
            return;
        }
        m_recent_menu->addSeparator();
        QAction *clearAct = m_recent_menu->addAction(QStringLiteral("Clear Menu"));
        connect(clearAct, &QAction::triggered, this, []() {
            AppSettings settings;
            settings.remove(QStringLiteral("recent_projects"));
        });
    }

    void onAddSource() {
        if (!m_state->has_project()) {
            QMessageBox::information(this, QStringLiteral("Add HDL Source"),
                                     QStringLiteral("Create or open a design first."));
            return;
        }
        QStringList paths =
            QFileDialog::getOpenFileNames(this, QStringLiteral("Add HDL Source(s)"), dialog_start_dir(m_state),
                                          QStringLiteral("HDL sources (*.vhd *.vhdl *.v *.sv);;All files (*)"));
        addSourcePaths(paths);
    }

    // Add every HDL source below a directory (recursive).
    void onAddFolder() {
        if (!m_state->has_project()) {
            QMessageBox::information(this, QStringLiteral("Add HDL Folder"),
                                     QStringLiteral("Create or open a design first."));
            return;
        }
        QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Add HDL Folder"),
                                                        dialog_start_dir(m_state));
        if (dir.isEmpty()) {
            return;
        }
        QStringList paths;
        QDirIterator it(dir, {QStringLiteral("*.vhd"), QStringLiteral("*.vhdl"), QStringLiteral("*.v"),
                              QStringLiteral("*.sv")},
                        QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            paths << it.next();
        }
        paths.sort();
        if (paths.isEmpty()) {
            statusBar()->showMessage(QStringLiteral("No HDL sources found in %1").arg(dir), 4000);
            return;
        }
        addSourcePaths(paths);
    }

    void addSourcePaths(const QStringList &paths) {
        if (paths.isEmpty()) {
            return;
        }
        int added = 0;
        QStringList failed;
        // Batch so the paths of one command are one undo step.
        m_state->begin_batch();
        for (const QString &p : paths) {
            if (m_state->add_library_path(p)) {
                added++;
            } else {
                QString err = m_state->last_error();
                failed << (err.isEmpty() ? p : QStringLiteral("%1 (%2)").arg(p, err));
            }
        }
        m_state->end_batch();
        if (!failed.isEmpty()) {
            // A folder can hold many files that fail; keep the dialog short.
            const int kMaxShown = 12;
            QString list = failed.mid(0, kMaxShown).join(QChar('\n'));
            if (failed.size() > kMaxShown) {
                list += QStringLiteral("\n... and %1 more").arg(failed.size() - kMaxShown);
            }
            QMessageBox::warning(this, QStringLiteral("Add HDL Source"),
                                 QStringLiteral("Failed to add:\n%1").arg(list));
        }
        statusBar()->showMessage(QStringLiteral("Added %1 source(s)").arg(added), 3000);
    }

    bool saveAsProject() {
        QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Save Design As"), dialog_start_dir(m_state),
                                                    QStringLiteral("HDL Compose Designs (*.hdlc)"));
        if (path.isEmpty()) {
            return false;
        }
        if (!path.endsWith(QStringLiteral(".hdlc"), Qt::CaseInsensitive)) {
            path += QStringLiteral(".hdlc");
        }
        if (!m_state->save_project_as(path)) {
            show_state_error(this, m_state, QStringLiteral("Save Design"));
            return false;
        }
        add_recent_project(path);
        statusBar()->showMessage(QStringLiteral("Saved to %1").arg(path), 3000);
        return true;
    }

    void onSaveProject() {
        if (!m_state->has_project()) {
            QMessageBox::information(this, QStringLiteral("Save"), QStringLiteral("No design to save."));
            return;
        }
        if (!flushEditor(QStringLiteral("Save Design"))) {
            return;
        }
        if (m_state->save_project()) {
            statusBar()->showMessage(QStringLiteral("Saved"), 3000);
        } else {
            saveAsProject();
        }
    }

    // Write the generated HDL. The default target is <top>.<ext> next to the
    // project file, with no dialog: this is the action the user repeats
    // most. `ask` (Generate HDL As...) or an unsaved project opens the
    // file dialog instead.
    void onGenerate(bool ask) {
        if (!m_state->has_project()) {
            QMessageBox::information(this, QStringLiteral("Generate HDL"), QStringLiteral("No design loaded."));
            return;
        }
        if (!flushEditor(QStringLiteral("Generate HDL"))) {
            return;
        }
        int lang = m_state->project_language();
        QString filter;
        QString lang_label;
        switch (lang) {
        case 0:
            filter = QStringLiteral("VHDL (*.vhd *.vhdl)");
            lang_label = QStringLiteral("VHDL");
            break;
        case 1:
            filter = QStringLiteral("SystemVerilog (*.sv *.v)");
            lang_label = QStringLiteral("SystemVerilog");
            break;
        default:
            QMessageBox::warning(this, QStringLiteral("Generate HDL"), QStringLiteral("Unknown design language."));
            return;
        }
        QString path = m_state->suggest_codegen_path();
        if (ask || m_state->current_project_path().isEmpty()) {
            path = QFileDialog::getSaveFileName(this, QStringLiteral("Generate %1").arg(lang_label), path, filter);
            if (path.isEmpty()) {
                return;
            }
        }
        if (m_state->generate_code(path)) {
            statusBar()->showMessage(QStringLiteral("Generated %1").arg(path), 5000);
        } else {
            show_state_error(this, m_state, QStringLiteral("Generate HDL"));
        }
    }

    void onReloadLibrary() {
        if (!m_state->has_project()) {
            QMessageBox::information(this, QStringLiteral("Refresh Library"), QStringLiteral("No design loaded."));
            return;
        }
        if (m_state->reload_library()) {
            statusBar()->showMessage(QStringLiteral("Library refreshed"), 3000);
        } else {
            show_state_error(this, m_state, QStringLiteral("Refresh Library"));
        }
    }

    void onCopySources() {
        QString proj_path = m_state->current_project_path();
        if (proj_path.isEmpty()) {
            QMessageBox::information(this, QStringLiteral("Copy Sources"),
                                     QStringLiteral("Save the design first so we know where to copy to."));
            return;
        }
        QDir proj_dir = QFileInfo(proj_path).absoluteDir();
        int n = m_state->library_path_count();
        if (n == 0) {
            QMessageBox::information(this, QStringLiteral("Copy Sources"),
                                     QStringLiteral("No library sources to copy."));
            return;
        }
        auto btn = QMessageBox::question(
            this, QStringLiteral("Copy Sources"),
            QStringLiteral("Copy %1 source file(s) into %2?").arg(n).arg(proj_dir.absolutePath()));
        if (btn != QMessageBox::Yes) {
            return;
        }
        int copied = 0;
        QStringList failures;
        QStringList originals;
        for (int i = 0; i < n; ++i) {
            originals << m_state->library_path(i);
        }
        // Batch so the path changes of one command are one undo step. The
        // loop has no return, so `end_batch` always runs.
        m_state->begin_batch();
        for (const QString &src : originals) {
            QFileInfo src_info(src);
            if (!src_info.exists()) {
                failures << QStringLiteral("%1 (missing)").arg(src);
                continue;
            }
            QString target = proj_dir.absoluteFilePath(src_info.fileName());
            if (QFileInfo(target) == src_info) {
                continue; // already in project dir
            }
            if (QFile::exists(target)) {
                auto overwrite = QMessageBox::question(this, QStringLiteral("Overwrite?"),
                                                       QStringLiteral("%1 exists. Overwrite?").arg(target));
                if (overwrite != QMessageBox::Yes) {
                    failures << QStringLiteral("%1 (skipped)").arg(src);
                    continue;
                }
                QFile::remove(target);
            }
            if (!QFile::copy(src, target)) {
                failures << QStringLiteral("%1 (copy failed)").arg(src);
                continue;
            }
            m_state->remove_library_path(src);
            m_state->add_library_path(target);
            copied++;
        }
        m_state->end_batch();
        QString msg = QStringLiteral("Copied %1 of %2 file(s).").arg(copied).arg(n);
        if (!failures.isEmpty()) {
            msg += QStringLiteral("\n\nIssues:\n%1").arg(failures.join(QChar('\n')));
        }
        QMessageBox::information(this, QStringLiteral("Copy Sources"), msg);
    }

    void onMatchByName() {
        QString sel = m_state->selected_instance();
        if (sel.isEmpty()) {
            statusBar()->showMessage(QStringLiteral("Match by Name: select an instance first"), 3000);
            return;
        }
        int count = m_state->match_by_name(sel);
        if (count > 0) {
            statusBar()->showMessage(QStringLiteral("Matched %1 port(s) by name").arg(count), 3000);
        } else {
            statusBar()->showMessage(QStringLiteral("No matching top-level ports found for '%1'").arg(sel), 3000);
        }
    }

    // Restore the editor panel to its default share of the window.
    void showEditorPanel() {
        QList<int> sizes = m_root_splitter->sizes();
        int total = 0;
        for (int s : sizes)
            total += s;
        if (total <= 0)
            return;
        // Give the editor panel ~25% of the splitter, leaving the rest split
        // 25/75 between sidebar and canvas.
        int editor_w = static_cast<int>(total * 0.25);
        if (editor_w < 300)
            editor_w = (std::min)(300, total - 100);
        int remaining = total - editor_w;
        int sidebar_w = static_cast<int>(remaining * 0.25);
        int canvas_w = remaining - sidebar_w;
        m_root_splitter->setSizes({sidebar_w, canvas_w, editor_w});
    }

    // Full diagnostic text behind the status bar's error/warning counts.
    void onShowValidationIssues() {
        rust::Vec<rust::String> msgs = m_state->validation_messages();
        QString text;
        for (const rust::String &m : msgs) {
            text += QString::fromUtf8(m.data(), static_cast<int>(m.size()));
            text += QChar('\n');
        }
        if (text.isEmpty()) {
            text = QStringLiteral("No validation issues.");
        }
        QDialog dlg(this);
        dlg.setWindowTitle(QStringLiteral("Validation Issues"));
        auto *view = new QPlainTextEdit(&dlg);
        view->setReadOnly(true);
        view->setPlainText(text);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        auto *layout = new QVBoxLayout(&dlg);
        layout->addWidget(view);
        layout->addWidget(buttons);
        dlg.resize(640, 360);
        dlg.exec();
    }

    void onShowCanvasControls() {
        QMessageBox box(this);
        box.setWindowTitle(QStringLiteral("Canvas Controls"));
        box.setTextFormat(Qt::RichText);
        box.setText(QStringLiteral(
            "<b>Wiring</b><br>"
            "Click a pin, then click another pin — or drag pin to pin. Esc cancels.<br>"
            "With a pin armed (dashed cyan ring), click an existing wire to join its net.<br>"
            "A connection joins the whole nets of the two pins; no pin loses its connection.<br>"
            "Alt+click (Option+click) a pin or a top port to disconnect it from its net.<br>"
            "Input-to-input wiring joins loads on one net (tool stays armed for fan-out).<br>"
            "Clicking anything that isn't a pin or wire cancels. Hover a wire to highlight its net.<br><br>"
            "<b>Right-click</b><br>"
            "Wire &rarr; set net alias (signal name in generated HDL).<br>"
            "Pin &rarr; promote to top-level port, connect slice, disconnect from net.<br>"
            "Module body &rarr; group ports into an interface bundle.<br>"
            "Bundle row: click folds/unfolds, right-click ungroups.<br><br>"
            "<b>Selection &amp; delete</b><br>"
            "Click selects; empty-canvas click deselects. Shift+click a top port to multi-select.<br>"
            "Delete / Backspace removes selected wires, instances, and top ports.<br><br>"
            "<b>Navigation</b><br>"
            "Middle-drag pans. Ctrl+scroll zooms. F or Ctrl+0 zooms to fit.<br>"
            "Drag a top port vertically to reposition it along the edge.<br><br>"
            "<b>Mini editor</b> (right pane)<br>"
            "Ctrl+Return or focus-out commits. Tab accepts a completion.<br>"
            "\"Top Level\" button edits the top entity's ports and generics.<br><br>"
            "<b>Sidebar</b><br>"
            "Ctrl+B hides or shows the left sidebar, Ctrl+\\ the editor.<br>"
            "Drag a library module onto the canvas to place it, or double-click it.<br>"
            "Double-click an instance to open its source (File &rarr; Preferences sets the editor)."));
        box.exec();
    }

  protected:
    void closeEvent(QCloseEvent *event) override {
        if (maybeSaveDirty() && stopTool()) {
            saveWindowState();
            event->accept();
        } else {
            event->ignore();
        }
    }

    // --- Toolchain runner -----------------------------------------------

    // Bottom dock the tool runs stream into. Created on first use.
    void ensureToolDock() {
        if (m_tool_dock) {
            return;
        }
        m_tool_dock = new QDockWidget(QStringLiteral("Tool Output"), this);
        m_tool_dock->setObjectName(QStringLiteral("ToolOutputDock"));
        auto *body = new QWidget(m_tool_dock);
        auto *layout = new QVBoxLayout(body);
        layout->setContentsMargins(4, 4, 4, 4);
        m_tool_output = new QPlainTextEdit(body);
        m_tool_output->setReadOnly(true);
        m_tool_output->setMaximumBlockCount(20000);
        QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        m_tool_output->setFont(mono);
        show_as_code(m_tool_output);
        auto *buttons = new QHBoxLayout();
        m_tool_cancel = new QPushButton(QStringLiteral("Cancel"), body);
        m_tool_cancel->setEnabled(false);
        auto *clear = new QPushButton(QStringLiteral("Clear"), body);
        buttons->addWidget(m_tool_cancel);
        buttons->addWidget(clear);
        buttons->addStretch();
        layout->addLayout(buttons);
        layout->addWidget(m_tool_output);
        m_tool_dock->setWidget(body);
        addDockWidget(Qt::BottomDockWidgetArea, m_tool_dock);

        m_tool_proc = new QProcess(this);
        m_tool_proc->setProcessChannelMode(QProcess::MergedChannels);
#ifdef Q_OS_UNIX
        // hdlc starts the tools (yosys, nextpnr, openFPGALoader). A session
        // of their own puts them all in one process group for stopTool.
        m_tool_proc->setChildProcessModifier([]() { ::setsid(); });
#endif
        connect(m_tool_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            // `finished` does not come for a process that did not start.
            if (error != QProcess::FailedToStart)
                return;
            m_tool_output->appendPlainText(
                QStringLiteral("== %1 did not start: %2 ==").arg(m_tool_verb, m_tool_proc->errorString()));
            statusBar()->showMessage(QStringLiteral("%1 did not start — see Tool Output").arg(m_tool_verb),
                                     8000);
            toolEnded();
        });
        connect(m_tool_proc, &QProcess::readyReadStandardOutput, this, [this]() {
            m_tool_output->moveCursor(QTextCursor::End);
            m_tool_output->insertPlainText(QString::fromLocal8Bit(m_tool_proc->readAllStandardOutput()));
            m_tool_output->moveCursor(QTextCursor::End);
        });
        connect(m_tool_proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
                [this](int code, QProcess::ExitStatus st) {
                    const bool ok = st == QProcess::NormalExit && code == 0;
                    m_tool_output->appendPlainText(
                        ok ? QStringLiteral("== %1 passed ==").arg(m_tool_verb)
                           : QStringLiteral("== %1 failed (exit %2) ==").arg(m_tool_verb).arg(code));
                    statusBar()->showMessage(ok ? QStringLiteral("%1 passed").arg(m_tool_verb)
                                                : QStringLiteral("%1 failed — see Tool Output").arg(m_tool_verb),
                                             8000);
                    toolEnded();
                    // A build opens the chip view. A flash also makes a new
                    // placement, but the user asked for the board, not the
                    // view: load again only when the dock is open.
                    if (ok && m_tool_verb == QStringLiteral("build"))
                        showChipView();
                    else if (ok && m_chip_dock && m_chip_dock->isVisible())
                        loadChipView();
                });
        connect(m_tool_cancel, &QPushButton::clicked, this, [this]() { stopTool(); });
        connect(clear, &QPushButton::clicked, this, [this]() { m_tool_output->clear(); });
    }

    void toolEnded() {
        m_tool_cancel->setEnabled(false);
        for (QAction *a : std::as_const(m_toolchain_actions)) {
            a->setEnabled(true);
        }
    }

    // Stop the tool run with each process that it started. Returns false
    // when the user lets a write of the flash memory go on.
    bool stopTool() {
        if (!m_tool_proc || m_tool_proc->state() == QProcess::NotRunning)
            return true;
        if (m_tool_writes_flash) {
            const auto btn = QMessageBox::warning(
                this, QStringLiteral("Stop Flash"),
                QStringLiteral("A stop now can leave the flash memory of the board incomplete. Stop?"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (btn != QMessageBox::Yes)
                return false;
        }
#ifdef Q_OS_UNIX
        // The run can end while the question is open.
        if (const qint64 pid = m_tool_proc->processId(); pid > 0)
            ::kill(-static_cast<pid_t>(pid), SIGKILL);
#endif
        m_tool_proc->kill();
        return true;
    }

    // --- Chip view ------------------------------------------------------

    // `build` writes `<top>.floorplan.json` next to the project file, the
    // same place as the default bitstream.
    QString chipViewPath() {
        const QFileInfo generated(m_state->suggest_codegen_path());
        return QFileInfo(m_state->current_project_path())
            .dir()
            .filePath(generated.completeBaseName() + QStringLiteral(".floorplan.json"));
    }

    bool loadChipView() {
        const bool ok = m_chip_view->load(chipViewPath());
        m_chip_info->setText(ok ? m_chip_view->summary()
                                : QStringLiteral("No placement yet. Run Toolchain > Build Bitstream."));
        // The view shows the first path after a load; the report puts the
        // clock-to-clock path first.
        {
            QSignalBlocker b(m_chip_paths);
            m_chip_paths->clear();
            m_chip_paths->addItems(m_chip_view->pathLabels());
            m_chip_paths->addItem(QStringLiteral("No critical path"));
        }
        showChipPath(0);
        return ok;
    }

    // Draw one critical path and list its hops. The last combo entry draws
    // no path.
    void showChipPath(int index) {
        const bool none = index < 0 || index >= m_chip_paths->count() - 1;
        m_chip_view->showPath(none ? -1 : index);
        QSignalBlocker b(m_chip_hops);
        m_chip_hops->clear();
        m_chip_hops->addItems(m_chip_view->hopLabels(none ? -1 : index));
        m_chip_hops->setVisible(m_chip_hops->count() > 0);
    }

    // Right dock with the device and the placed design. Created on first use.
    void showChipView() {
        if (!m_state->has_project() || m_state->current_project_path().isEmpty()) {
            statusBar()->showMessage(QStringLiteral("Chip View needs a saved design"), 4000);
            return;
        }
        if (!m_chip_dock) {
            m_chip_dock = new QDockWidget(QStringLiteral("Chip View"), this);
            m_chip_dock->setObjectName(QStringLiteral("ChipViewDock"));
            auto *body = new QWidget(m_chip_dock);
            auto *layout = new QVBoxLayout(body);
            layout->setContentsMargins(4, 4, 4, 4);
            m_chip_info = new QLabel(body);
            m_chip_info->setWordWrap(true);
            m_chip_info->setTextInteractionFlags(Qt::TextSelectableByMouse);
            QString legend;
            for (int k = 0; k < chipview::kindNames().size(); ++k) {
                legend += QStringLiteral("<span style=\"color:%1\">&#9632;</span> %2 &nbsp; ")
                              .arg(chipview::kindColor(k).name(), chipview::kindNames().at(k));
            }
            auto *legend_label = new QLabel(legend, body);
            m_chip_view = new chipview::FloorplanView(body);
            // A click on a tile selects the instance that owns most of its
            // cells. The owners also hold group names and names from inside
            // a module; only an instance of this schematic is in the tree.
            m_chip_view->onTilePicked = [this](const QStringList &owners) {
                for (const QString &name : owners) {
                    const auto hits = m_tree_model->match(m_tree_model->index(0, 0), Qt::UserRole, name, 1,
                                                          Qt::MatchExactly | Qt::MatchRecursive);
                    if (!hits.isEmpty()) {
                        m_state->set_selected_instance(name);
                        statusBar()->showMessage(QStringLiteral("Tile cells come from %1").arg(name), 5000);
                        return;
                    }
                }
                statusBar()->showMessage(QStringLiteral("No instance of the schematic owns these cells"), 5000);
            };
            // Critical paths: a combo to pick the path, and its hops in a
            // list below the device. A click on a hop selects the instance
            // that owns the destination cell.
            m_chip_paths = new QComboBox(body);
            m_chip_hops = new QListWidget(body);
            m_chip_hops->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
            show_as_code(m_chip_hops);
            m_chip_hops->setMaximumHeight(170);
            connect(m_chip_paths, &QComboBox::currentIndexChanged, this, [this](int i) { showChipPath(i); });
            connect(m_chip_hops, &QListWidget::currentRowChanged, this,
                    [this](int row) { m_chip_view->selectHop(row); });
            layout->addWidget(m_chip_info);
            layout->addWidget(legend_label);
            layout->addWidget(m_chip_paths);
            layout->addWidget(m_chip_view, 1);
            layout->addWidget(m_chip_hops);
            m_chip_dock->setWidget(body);
            addDockWidget(Qt::RightDockWidgetArea, m_chip_dock);
            // The device is wider than the minimum dock width shows well.
            resizeDocks({m_chip_dock}, {width() * 2 / 5}, Qt::Horizontal);
        }
        m_chip_dock->show();
        m_chip_dock->raise();
        loadChipView();
        m_chip_view->highlight(m_state->selected_instance());
    }

    // The CLI reads the project from disk — an unsaved buffer would silently
    // run against stale state, so force a save first.
    bool ensureSavedForTool() {
        if (!m_state->has_project()) {
            QMessageBox::information(this, QStringLiteral("Toolchain"), QStringLiteral("No design loaded."));
            return false;
        }
        if (!flushEditor(QStringLiteral("Toolchain"))) {
            return false;
        }
        if (m_state->current_project_path().isEmpty()) {
            QMessageBox::information(this, QStringLiteral("Toolchain"),
                                     QStringLiteral("Save the design first — toolchain runs read it from disk."));
            return saveAsProject();
        }
        if (m_state->getDirty()) {
            auto btn = QMessageBox::question(
                this, QStringLiteral("Toolchain"),
                QStringLiteral("The design has unsaved changes. Save and run?"),
                QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Save);
            if (btn != QMessageBox::Save) {
                return false;
            }
            return m_state->save_project() || saveAsProject();
        }
        return true;
    }

    static QString board_settings_key(const QString &project_path) {
        return QStringLiteral("toolchain/board/%1").arg(project_path);
    }

    // The board that an earlier version stored for this project in QSettings.
    QString legacyBoard() {
        AppSettings settings;
        return settings.value(board_settings_key(m_state->current_project_path())).toString();
    }

    // The board of this project: the `board` key of its toolchain config,
    // else the QSettings value of an earlier version. This reads only.
    QString boardForProject() {
        const QString board = m_state->project_board();
        return board.isEmpty() ? legacyBoard() : board;
    }

    // Write the board into the toolchain config of the project. The config
    // is then the one place that names the board, so remove the QSettings
    // value of an earlier version.
    bool storeBoard(const QString &board_path) {
        if (!m_state->set_project_board(board_path)) {
            show_state_error(this, m_state, QStringLiteral("Select Board"));
            return false;
        }
        AppSettings settings;
        settings.remove(board_settings_key(m_state->current_project_path()));
        updateBoardActionText(m_state->project_board());
        return true;
    }

    // Pick a *.board.json for this project; the toolchain config of the
    // project remembers it. Returns the chosen path, empty on cancel.
    QString selectBoard() {
        // The config is a file next to the project file.
        if (m_state->current_project_path().isEmpty() && !ensureSavedForTool()) {
            return {};
        }
        QString start = boardForProject();
        if (start.isEmpty()) {
            start = dialog_start_dir(m_state);
        }
        QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Select Board Definition"), start,
                                                    QStringLiteral("Board definition (*.board.json)"));
        if (path.isEmpty() || !storeBoard(path)) {
            return {};
        }
        return path;
    }

    void updateBoardActionText(const QString &board_path) {
        QString label = QFileInfo(board_path).fileName();
        QFile f(board_path);
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
            const QString name = doc.object().value(QStringLiteral("name")).toString();
            if (!name.isEmpty()) {
                label = name;
            }
        }
        m_select_board_act->setText(QStringLiteral("Select Boar&d... (%1)").arg(label));
    }

    // Run one CLI subcommand against the saved project; one run at a time.
    void runTool(const QString &verb, const QStringList &extra_args, bool needs_board) {
        if (!ensureSavedForTool()) {
            return;
        }
        ensureToolDock();
        if (m_tool_proc->state() != QProcess::NotRunning) {
            statusBar()->showMessage(QStringLiteral("A toolchain run is already in progress"), 4000);
            return;
        }
        const QString project = m_state->current_project_path();
        // The CLI reads the board from the toolchain config of the project.
        // Put it there first: from the QSettings value of an earlier
        // version, else from the file dialog.
        if (needs_board && m_state->project_board().isEmpty()) {
            const QString old_board = legacyBoard();
            const bool stored = old_board.isEmpty() ? !selectBoard().isEmpty() : storeBoard(old_board);
            if (!stored) {
                return;
            }
        }
        QStringList args{verb, project};
        args << extra_args;

        m_tool_verb = verb;
        m_tool_writes_flash = extra_args.contains(QStringLiteral("--flash"));
        m_tool_dock->show();
        m_tool_output->appendPlainText(
            QStringLiteral("== hdlc %1 ==").arg(args.join(QStringLiteral(" "))));
        for (QAction *a : std::as_const(m_toolchain_actions)) {
            a->setEnabled(false);
        }
        m_tool_cancel->setEnabled(true);
        m_tool_proc->setWorkingDirectory(QFileInfo(project).absolutePath());
#ifdef Q_OS_WIN
        m_tool_proc->start(QCoreApplication::applicationFilePath(), args);
#else
        // Through the login shell, so the tools on the user's PATH
        // (oss-cad-suite) are found when the app was started from Finder.
        // `exec` replaces the shell, so Cancel still kills the CLI itself.
        QString line = QStringLiteral("exec ") + sh_quote(QCoreApplication::applicationFilePath());
        for (const QString &a : std::as_const(args)) {
            line += QChar(' ');
            line += sh_quote(a);
        }
        QString shell = qEnvironmentVariable("SHELL");
        if (shell.isEmpty())
            shell = QStringLiteral("/bin/sh");
        m_tool_proc->start(shell, {QStringLiteral("-l"), QStringLiteral("-c"), line});
#endif
    }

  private:
    // --- Members --------------------------------------------------------

    AppState *m_state = nullptr;
    QIcon m_dirty_icon;
    QSplitter *m_root_splitter = nullptr;
    QStandardItemModel *m_tree_model = nullptr;
    QTreeView *m_tree_view = nullptr;
    QStandardItemModel *m_library_model = nullptr;
    QListView *m_library_view = nullptr;
    QListWidget *m_designs_list = nullptr;
    CanvasView *m_canvas = nullptr;
    QMenu *m_recent_menu = nullptr;
    std::unique_ptr<CanvasLayer> m_canvas_layer;
    QWidget *m_editor_panel = nullptr;
    QWidget *m_sidebar = nullptr;
    QPushButton *m_editor_top_level_btn = nullptr;
    QPlainTextEdit *m_editor = nullptr;
    MiniEditorHighlighter *m_highlighter = nullptr;
    QStringListModel *m_completer_model = nullptr;
    QCompleter *m_completer = nullptr;
    QTimer *m_parse_timer = nullptr;
    QTimer *m_autosave_timer = nullptr;
    QFileSystemWatcher *m_fs_watcher = nullptr;
    QAction *m_undo_act = nullptr;
    QAction *m_redo_act = nullptr;
    QAction *m_show_editor_act = nullptr;
    QAction *m_show_sidebar_act = nullptr;
    QPushButton *m_issues_btn = nullptr;
    bool m_has_stored_geometry = false;

    // Toolchain runner state.
    QDockWidget *m_tool_dock = nullptr;
    QPlainTextEdit *m_tool_output = nullptr;
    QPushButton *m_tool_cancel = nullptr;
    QProcess *m_tool_proc = nullptr;
    QList<QAction *> m_toolchain_actions;
    QAction *m_select_board_act = nullptr;
    QString m_tool_verb;
    bool m_tool_writes_flash = false; // the run writes the flash memory of the board

    // Chip view state.
    QDockWidget *m_chip_dock = nullptr;
    QLabel *m_chip_info = nullptr;
    chipview::FloorplanView *m_chip_view = nullptr;
    QComboBox *m_chip_paths = nullptr;
    QListWidget *m_chip_hops = nullptr;

    // Mini-editor state.
    bool m_top_level_mode = false;
    QString m_editor_inst; // instance shown in the buffer; empty = none
    bool m_editor_editing = false;     // user typing; suppress auto-repopulate
    bool m_editor_suppressing = false; // programmatic setPlainText guard
    // Text that the model refused, by editorKey(). It stays until a commit
    // of its buffer passes or another design opens.
    QMap<QString, QString> m_drafts;
    bool m_opening = false; // project_loaded comes from an open, not from an edit
};

} // anonymous namespace

// Forwards the operating system's "open this file" request (macOS Finder
// double-click on a .hdlc file) to a callback.
class FileOpenFilter : public QObject {
  public:
    FileOpenFilter(std::function<void(const QString &)> on_open, QObject *parent)
        : QObject(parent), m_on_open(std::move(on_open)) {}

  protected:
    bool eventFilter(QObject *obj, QEvent *ev) override {
        if (ev->type() == QEvent::FileOpen) {
            m_on_open(static_cast<QFileOpenEvent *>(ev)->file());
            return true;
        }
        return QObject::eventFilter(obj, ev);
    }

  private:
    std::function<void(const QString &)> m_on_open;
};

#ifdef HDLC_GUI_TESTS
// Entry points for gui_tests.cpp. The tests use the real window through its
// widgets and its actions. They need this file only to make the window and
// to open a project the way the operating system does.
QMainWindow *hdlc_test_new_window() {
    return new MainWindow();
}

void hdlc_test_open_project(QMainWindow *window, const QString &path) {
    static_cast<MainWindow *>(window)->openFromSystem(path);
}

void hdlc_test_keep_settings_in(const QString &dir) {
    keep_settings_in(dir);
}

void hdlc_test_apply_theme() {
    apply_material_dark_theme(*qApp);
}

// The program and the arguments of the process that Goto Source starts.
QStringList hdlc_test_editor_launch(const QString &command, const QString &terminal,
                                   const QString &source_path) {
    const EditorLaunch launch = editor_launch(command, terminal, source_path);
    return QStringList{launch.program} + launch.args;
}
#endif

// `argv` holds the arguments of the process with no change; see gui::run in
// mod.rs for the reason. `project` is the project to open, or null.
extern "C" int run_gui(int *argc, char **argv, const char *project) {
    // HiDPI: pass-through fractional scale factors (e.g. 2x Retina) without
    // rounding — keeps fonts and pixmaps crisp on macOS.
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    QApplication app(*argc, argv);
    app.setOrganizationName(QStringLiteral("hdl-compose"));
    app.setApplicationName(QStringLiteral("HDL Compose"));
    app.setStyle(QStringLiteral("Fusion"));
    apply_material_dark_theme(app);

    // A test of the application gives a folder for the settings in
    // HDLC_SETTINGS_DIR. Then the application does not read or change the
    // settings of the user.
    const QString settings_dir = qEnvironmentVariable("HDLC_SETTINGS_DIR");
    if (!settings_dir.isEmpty()) {
        keep_settings_in(settings_dir);
    }

    const QString initial_project = project ? QString::fromLocal8Bit(project) : QString();

    MainWindow window;
    app.installEventFilter(new FileOpenFilter([&window](const QString &path) { window.openFromSystem(path); }, &app));
    window.showInitial();
    // After the first event-loop turn, so the viewport has its final size
    // when the project is fitted to it.
    QTimer::singleShot(0, &window, [&window, initial_project]() { window.openInitialProject(initial_project); });
    return app.exec();
}
