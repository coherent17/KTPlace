#include "gui/kt_mainWindow.h"

#include "kt_option.h"

#include "gui/kt_detailsPanel.h"
#include "gui/kt_dialogPlacement.h"
#include "gui/kt_layoutCommands.h"
#include "gui/kt_layoutView.h"
#include "gui/kt_locateDialog.h"
#include "gui/kt_logView.h"
#include "gui/kt_tclConsole.h"
#include "gui/kt_visibilityPanel.h"

#include <QAction>
#include <QCloseEvent>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QSettings>
#include <QStatusBar>
#include <QStringList>
#include <QTimer>
#include <QToolBar>
#include <filesystem>
#include <optional>
#include <utility>

namespace ktplace::gui {

namespace {

constexpr int liveDetailsMs = 250;
constexpr int layoutVersion = 2;
constexpr qsizetype recentLimit = 8;
const QString settingsOrganisation = QStringLiteral("KTPlace");
const QString settingsApplication = QStringLiteral("KTPlace");
const QString geometryKey = QStringLiteral("window/geometry");
const QString stateKey = QStringLiteral("window/state");
const QString recentKey = QStringLiteral("recentDesigns");

QString describe(const LayoutFrame &frame) {
    return QStringLiteral("%1   HPWL %2")
        .arg(QString::fromStdString(frame.stage))
        .arg(frame.hpwl, 0, 'e', 6);
}

std::string getDefaultWorkDir(const QString &design) {
    return (std::filesystem::current_path() / "output" / QFileInfo(design).fileName().toStdString())
        .string();
}

QDockWidget *getDockFor(QMainWindow &window, const QString &title, const QString &name,
                        QWidget *content) {
    auto *dock = new QDockWidget(title, &window);
    dock->setObjectName(name);
    dock->setWidget(content);
    return dock;
}

QString chooseExisting(QWidget &parent, const QString &title, const QString &start,
                       QFileDialog::FileMode mode, const QString &filter = {}) {
    QFileDialog dialog(&parent, title, start, filter);
    dialog.setFileMode(mode);
    placeOver(dialog, parent);
    return dialog.exec() == QDialog::Accepted ? dialog.selectedFiles().value(0) : QString();
}

QString chooseNewFile(QWidget &parent, const QString &title, const QString &start,
                      const QString &filter) {
    QFileDialog dialog(&parent, title, start, filter);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix(QStringLiteral("png"));
    placeOver(dialog, parent);
    return dialog.exec() == QDialog::Accepted ? dialog.selectedFiles().value(0) : QString();
}

}  // namespace

class MainWindow::Impl {
public:
    Impl(MainWindow &owner, RunRequest initialRequest)
        : window(owner),
          keepWorkDir(initialRequest.design.empty() && !initialRequest.workDir.empty()),
          request(std::move(initialRequest)),
          view(new LayoutView(&owner)),
          log(new LogView(&owner)),
          stage(new QLabel(&owner)),
          cursor(new QLabel(&owner)),
          console(new TclConsole(&owner)),
          visibility(new VisibilityPanel(&owner)),
          details(new DetailsPanel(&owner)),
          locate(new LocateDialog(&owner)),
          runner(&owner, {.frame =
                              [this](LayoutFrame frame) {
                                  showFrame(std::move(frame));
                              },
                          .finished =
                              [this](const RunResult &result) {
                                  finished(result);
                              }}) {}

    MainWindow &window;
    bool keepWorkDir;
    RunRequest request;
    LayoutView *view;
    LogView *log;
    QLabel *stage;
    QLabel *cursor;
    TclConsole *console;
    VisibilityPanel *visibility;
    DetailsPanel *details;
    LocateDialog *locate;
    QDockWidget *logDock = nullptr;
    QDockWidget *detailsDock = nullptr;
    QDockWidget *visibilityDock = nullptr;
    QDockWidget *consoleDock = nullptr;
    QMenu *recentMenu = nullptr;
    QAction *openAction = nullptr;
    QAction *scriptAction = nullptr;
    QAction *runAction = nullptr;
    QAction *stopAction = nullptr;
    QTimer detailsTimer;
    bool loading = false;
    std::function<void(const RunResult &)> finishedCallback;
    Runner runner;
    std::optional<LayoutCommandBinding> commands;

    void build();
    void buildPanels();
    void buildActions();
    void restoreLayout();
    void refresh();
    void showFrame(LayoutFrame frame);
    void rememberDesign(const QString &design) const;
    void fillRecentMenu();
    void saveViewImage();
    [[nodiscard]] RunRequest getConsoleRequest() const;
    void finished(const RunResult &result);
    void showOutcome(const RunResult &result);
    void openLocateDialog();
};

void MainWindow::Impl::build() {
    window.setWindowTitle(QStringLiteral("KTPlace"));
    window.setCentralWidget(view);
    buildPanels();
    buildActions();
    window.statusBar()->addPermanentWidget(cursor);
    window.statusBar()->addPermanentWidget(stage);
    cursor->setMinimumWidth(
        cursor->fontMetrics().horizontalAdvance(QStringLiteral("x 000000000.0   y 000000000.0")));
    restoreLayout();
    commands.emplace(*view);
    refresh();
}

void MainWindow::Impl::buildPanels() {
    logDock = getDockFor(window, QStringLiteral("Log"), QStringLiteral("log"), log);
    logDock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
    window.addDockWidget(Qt::BottomDockWidgetArea, logDock);
    consoleDock =
        getDockFor(window, QStringLiteral("Tcl Console"), QStringLiteral("tclConsole"), console);
    consoleDock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
    window.setTabPosition(Qt::BottomDockWidgetArea, QTabWidget::North);
    window.tabifyDockWidget(logDock, consoleDock);
    logDock->setTitleBarWidget(new QWidget(logDock));
    consoleDock->setTitleBarWidget(new QWidget(consoleDock));
    logDock->raise();

    detailsDock = getDockFor(window, QStringLiteral("Details"), QStringLiteral("details"), details);
    window.addDockWidget(Qt::LeftDockWidgetArea, detailsDock);
    visibilityDock =
        getDockFor(window, QStringLiteral("Visibility"), QStringLiteral("visibility"), visibility);
    window.addDockWidget(Qt::RightDockWidgetArea, visibilityDock);
    visibilityDock->hide();

    console->onCommand([this](const QString &command) {
        if (!runner.execute(command.toStdString(), getConsoleRequest())) {
            console->append(QStringLiteral("busy: wait for the current run, or press Stop"),
                            TclConsole::Kind::Error);
            return;
        }
        refresh();
    });

    visibility->setStyle(view->getStyle());
    visibility->onChanged([this](const DisplayStyle &style) {
        view->setStyle(style);
    });
    view->onStyleChanged([this](const DisplayStyle &style) {
        visibility->setStyle(style);
    });

    detailsTimer.setSingleShot(true);
    QObject::connect(&detailsTimer, &QTimer::timeout, &window, [this] {
        details->describe(view->getFrame(), view->getSelection());
    });
    view->getSelection().subscribe([this] {
        detailsTimer.start(0);
    });
    details->onNetChosen([this](std::uint32_t net, bool zoom) {
        view->getSelection().markNets({net});
        const BBox area = view->getFrame().getNetBounds(net);
        if (zoom && !area.isEmpty()) {
            view->zoomTo(area);
        }
    });

    view->onCursorMoved([this](std::optional<QPointF> at) {
        cursor->setText(
            at ? QStringLiteral("x %1   y %2").arg(at->x(), 0, 'f', 1).arg(at->y(), 0, 'f', 1)
               : QString());
    });

    locate->onChosen(
        [this](LocateDialog::Target target, std::vector<std::uint32_t> ids, bool zoom) {
            if (target == LocateDialog::Target::Cells) {
                view->getSelection().selectCells(std::move(ids));
            } else {
                view->getSelection().markNets(std::move(ids));
            }
            if (zoom) {
                view->zoomToSelection();
            }
        });
}

void MainWindow::Impl::openLocateDialog() {
    locate->setLayoutGeometry(view->getFrame().geometry);
    if (!locate->isVisible()) {
        placeOver(*locate, window);
    }
    locate->show();
    locate->raise();
    locate->activateWindow();
}

void MainWindow::Impl::buildActions() {
    QMenu *file = window.menuBar()->addMenu(QStringLiteral("&File"));
    openAction =
        file->addAction(QStringLiteral("Open Design..."), QKeySequence::Open, &window, [this] {
            const QString design =
                chooseExisting(window, QStringLiteral("Open a design directory"),
                               QString::fromStdString(request.design), QFileDialog::Directory);
            if (!design.isEmpty()) {
                window.openDesign(design);
            }
        });
    recentMenu = file->addMenu(QStringLiteral("Recent Designs"));
    QObject::connect(recentMenu, &QMenu::aboutToShow, &window, [this] {
        fillRecentMenu();
    });
    scriptAction = file->addAction(QStringLiteral("Tcl Script..."), &window, [this] {
        const QString script = chooseExisting(
            window, QStringLiteral("Configure the run"), QString::fromStdString(request.script),
            QFileDialog::ExistingFile, QStringLiteral("Tcl scripts (*.tcl)"));
        if (!script.isEmpty()) {
            request.script = script.toStdString();
        }
        refresh();
    });
    file->addSeparator();
    file->addAction(QStringLiteral("Save View Image..."), Qt::CTRL | Qt::SHIFT | Qt::Key_S, &window,
                    [this] {
                        saveViewImage();
                    });
    file->addSeparator();
    file->addAction(QStringLiteral("Quit"), QKeySequence::Quit, &window, &QWidget::close);

    QMenu *edit = window.menuBar()->addMenu(QStringLiteral("&Edit"));
    QAction *locateAction =
        edit->addAction(QStringLiteral("Locate..."), QKeySequence::Find, &window, [this] {
            openLocateDialog();
        });
    edit->addAction(QStringLiteral("Select None"), Qt::CTRL | Qt::SHIFT | Qt::Key_A, &window,
                    [this] {
                        view->getSelection().clear();
                    });
    edit->addSeparator();
    edit->addAction(QStringLiteral("Show Connectivity"), Qt::CTRL | Qt::Key_E, view,
                    &LayoutView::showConnectivity);
    edit->addAction(QStringLiteral("Hide Connectivity"), Qt::CTRL | Qt::SHIFT | Qt::Key_E, view,
                    &LayoutView::hideConnectivity);

    QMenu *show = window.menuBar()->addMenu(QStringLiteral("&View"));
    QAction *fit =
        show->addAction(QStringLiteral("Zoom Fit"), Qt::Key_F, view, &LayoutView::zoomFit);
    QAction *toSelection = show->addAction(QStringLiteral("Zoom to Selection"), Qt::Key_Z, view,
                                           &LayoutView::zoomToSelection);
    show->addSeparator();
    show->addAction(detailsDock->toggleViewAction());
    show->addAction(visibilityDock->toggleViewAction());
    show->addAction(QStringLiteral("Log"), Qt::CTRL | Qt::Key_L, &window, [this] {
        logDock->show();
        logDock->raise();
    });
    show->addAction(QStringLiteral("Tcl Console"), Qt::CTRL | Qt::Key_T, &window, [this] {
        consoleDock->show();
        consoleDock->raise();
        console->focusInput();
    });

    QMenu *place = window.menuBar()->addMenu(QStringLiteral("&Place"));
    runAction =
        place->addAction(QStringLiteral("Run"), Qt::CTRL | Qt::Key_R, &window, &MainWindow::run);
    stopAction =
        place->addAction(QStringLiteral("Stop"), Qt::Key_Escape, &window, &MainWindow::stop);

    QMenu *help = window.menuBar()->addMenu(QStringLiteral("&Help"));
    help->addAction(QStringLiteral("Mouse and Keys"), &window, [this] {
        showNote(window, QStringLiteral("Mouse and Keys"),
                 QStringLiteral(
                     "<table cellpadding=3>"
                     "<tr><td><b>Click</b></td><td>select a cell</td></tr>"
                     "<tr><td><b>Ctrl+click</b></td><td>add or remove a cell</td></tr>"
                     "<tr><td><b>Drag</b> or <b>middle drag</b></td><td>pan</td></tr>"
                     "<tr><td><b>Shift+drag</b></td><td>zoom to the box</td></tr>"
                     "<tr><td><b>Wheel</b>, <b>+</b>, <b>-</b></td><td>zoom</td></tr>"
                     "<tr><td><b>F</b></td><td>zoom to fit</td></tr>"
                     "<tr><td><b>Z</b></td><td>zoom to the selection</td></tr>"
                     "<tr><td><b>Ctrl+F</b></td><td>locate cells or nets</td></tr>"
                     "<tr><td><b>Ctrl+Shift+A</b></td><td>select none</td></tr>"
                     "<tr><td><b>Ctrl+E</b>, <b>Ctrl+Shift+E</b></td><td>show or hide the "
                     "connectivity of the selection</td></tr>"
                     "<tr><td><b>Right-click</b></td><td>connectivity, routing demand and view "
                     "options</td></tr>"
                     "</table>"));
    });
    help->addAction(QStringLiteral("About KTPlace"), &window, [this] {
        showNote(window, QStringLiteral("About KTPlace"),
                 QStringLiteral("<h3>KTPlace %1</h3><p>Know Thyself Placement "
                                "Engine: global placement, legalization and "
                                "detailed placement for standard-cell designs.</p>")
                     .arg(QString::fromUtf8(version)));
    });

    QToolBar *runTools = window.addToolBar(QStringLiteral("Run"));
    runTools->setObjectName(QStringLiteral("run"));
    runTools->addAction(openAction);
    runTools->addAction(scriptAction);
    runTools->addSeparator();
    runTools->addAction(runAction);
    runTools->addAction(stopAction);
    QToolBar *viewTools = window.addToolBar(QStringLiteral("View"));
    viewTools->setObjectName(QStringLiteral("view"));
    viewTools->addAction(fit);
    viewTools->addAction(toSelection);
    viewTools->addAction(locateAction);
    viewTools->addSeparator();
    QAction *showVisibility = visibilityDock->toggleViewAction();
    showVisibility->setToolTip(QStringLiteral("Show or hide the Visibility panel"));
    viewTools->addAction(showVisibility);
}

void MainWindow::Impl::restoreLayout() {
    const QSettings settings(settingsOrganisation, settingsApplication);
    if (!settings.contains(geometryKey)) {
        window.resize(1280, 860);
        return;
    }
    window.restoreGeometry(settings.value(geometryKey).toByteArray());
    window.restoreState(settings.value(stateKey).toByteArray(), layoutVersion);
    visibilityDock->hide();
}

void MainWindow::Impl::rememberDesign(const QString &given) const {
    const QString design = QFileInfo(given).absoluteFilePath();
    QSettings settings(settingsOrganisation, settingsApplication);
    QStringList recent = settings.value(recentKey).toStringList();
    recent.removeAll(design);
    recent.prepend(design);
    settings.setValue(recentKey, recent.mid(0, recentLimit));
}

void MainWindow::Impl::fillRecentMenu() {
    recentMenu->clear();
    const QSettings settings(settingsOrganisation, settingsApplication);
    const QStringList recent = settings.value(recentKey).toStringList();
    for (const QString &design : recent) {
        QAction *entry = recentMenu->addAction(design, &window, [this, design] {
            window.openDesign(design);
        });
        entry->setEnabled(!runner.isRunning() && QFileInfo(design).isDir());
    }
    if (recent.isEmpty()) {
        recentMenu->addAction(QStringLiteral("No recent designs"))->setEnabled(false);
        return;
    }
    recentMenu->addSeparator();
    recentMenu->addAction(QStringLiteral("Clear Recent Designs"), &window, [] {
        QSettings(settingsOrganisation, settingsApplication).remove(recentKey);
    });
}

void MainWindow::Impl::saveViewImage() {
    const QString file =
        chooseNewFile(window, QStringLiteral("Save the view as an image"),
                      QStringLiteral("layout.png"), QStringLiteral("Images (*.png *.jpg)"));
    if (file.isEmpty()) {
        return;
    }
    if (view->capture().save(file)) {
        window.statusBar()->showMessage(QStringLiteral("Saved %1").arg(file));
    } else {
        showNote(window, QStringLiteral("Save View Image"),
                 QStringLiteral("Cannot write %1").arg(file.toHtmlEscaped()));
    }
}

void MainWindow::Impl::showFrame(LayoutFrame frame) {
    stage->setText(describe(frame));
    const bool newGeometry = frame.geometry != view->getFrame().geometry;
    view->setFrame(std::move(frame));
    if (newGeometry) {
        locate->setLayoutGeometry(view->getFrame().geometry);
        detailsTimer.start(0);
    } else if (!detailsTimer.isActive() && !view->getSelection().empty()) {
        detailsTimer.start(liveDetailsMs);
    }
}

RunRequest MainWindow::Impl::getConsoleRequest() const {
    RunRequest session = request;
    if (session.workDir.empty()) {
        session.workDir = session.design.empty()
                              ? (std::filesystem::current_path() / "output" / "session").string()
                              : getDefaultWorkDir(QString::fromStdString(session.design));
    }
    return session;
}

void MainWindow::Impl::refresh() {
    const bool busy = runner.isRunning();
    console->setBusy(busy);
    openAction->setEnabled(!busy);
    scriptAction->setEnabled(!busy);
    runAction->setEnabled(!busy && !request.design.empty());
    stopAction->setEnabled(busy);
    if (busy) {
        window.statusBar()->showMessage(
            QStringLiteral("%1 %2 ...")
                .arg(loading ? QStringLiteral("Loading") : QStringLiteral("Placing"),
                     QString::fromStdString(request.design)));
        return;
    }
    QString message = request.design.empty() ? QStringLiteral("Open a design to place")
                                             : QString::fromStdString(request.design);
    if (!request.script.empty()) {
        message += QStringLiteral("   script %1").arg(QString::fromStdString(request.script));
    }
    window.statusBar()->showMessage(message);
}

void MainWindow::Impl::finished(const RunResult &result) {
    loading = false;
    refresh();
    showOutcome(result);
    if (finishedCallback) {
        finishedCallback(result);
    }
}

void MainWindow::Impl::showOutcome(const RunResult &result) {
    const QString text = QString::fromStdString(result.message);
    if (result.fromConsole) {
        if (!text.isEmpty()) {
            console->append(text, result.outcome == RunResult::Outcome::Evaluated
                                      ? TclConsole::Kind::Result
                                      : TclConsole::Kind::Error);
        }
        return;
    }
    const auto getSummary = [&] {
        switch (result.outcome) {
            case RunResult::Outcome::Placed:
                return QStringLiteral("Placed: %1").arg(text);
            case RunResult::Outcome::Loaded:
                return QStringLiteral(
                           "Loaded %1: Run places it, or step through it in the Tcl Console")
                    .arg(text);
            case RunResult::Outcome::Stopped:
                return QStringLiteral("Stopped");
            case RunResult::Outcome::Failed:
                return QStringLiteral("Failed: %1").arg(text);
            case RunResult::Outcome::Evaluated:
                break;
        }
        return text;
    };
    window.statusBar()->showMessage(getSummary());
}

MainWindow::MainWindow(RunRequest request, QWidget *parent)
    : QMainWindow(parent), pImpl(std::make_unique<Impl>(*this, std::move(request))) {
    pImpl->build();
}

MainWindow::~MainWindow() = default;

void MainWindow::openDesign(const QString &design) {
    if (pImpl->runner.isRunning()) {
        return;
    }
    pImpl->request.design = design.toStdString();
    if (!pImpl->keepWorkDir) {
        pImpl->request.workDir = getDefaultWorkDir(design);
    }
    pImpl->rememberDesign(design);
    pImpl->view->setFrame({});
    pImpl->stage->clear();
    pImpl->log->clear();
    pImpl->loading = pImpl->runner.open(pImpl->getConsoleRequest());
    pImpl->refresh();
}

void MainWindow::run() {
    if (pImpl->request.design.empty()) {
        return;
    }
    if (pImpl->request.workDir.empty()) {
        pImpl->request.workDir = getDefaultWorkDir(QString::fromStdString(pImpl->request.design));
    }
    pImpl->rememberDesign(QString::fromStdString(pImpl->request.design));
    pImpl->log->clear();
    if (pImpl->runner.start(pImpl->request)) {
        pImpl->refresh();
    }
}

void MainWindow::stop() {
    pImpl->runner.stop();
}

bool MainWindow::isRunning() const {
    return pImpl->runner.isRunning();
}

LayoutView *MainWindow::getLayoutView() const {
    return pImpl->view;
}

LogView *MainWindow::getLogView() const {
    return pImpl->log;
}

TclConsole *MainWindow::getTclConsole() const {
    return pImpl->console;
}

VisibilityPanel *MainWindow::getVisibilityPanel() const {
    return pImpl->visibility;
}

DetailsPanel *MainWindow::getDetailsPanel() const {
    return pImpl->details;
}

LocateDialog *MainWindow::getLocateDialog() const {
    return pImpl->locate;
}

QString MainWindow::getCursorText() const {
    return pImpl->cursor->text();
}

QString MainWindow::getStatus() const {
    return statusBar()->currentMessage();
}

void MainWindow::onFinished(std::function<void(const RunResult &)> callback) {
    pImpl->finishedCallback = std::move(callback);
}

void MainWindow::closeEvent(QCloseEvent *event) {
    pImpl->runner.stop();
    QSettings settings(settingsOrganisation, settingsApplication);
    settings.setValue(geometryKey, saveGeometry());
    settings.setValue(stateKey, saveState(layoutVersion));
    event->accept();
}

}  // namespace ktplace::gui
