/***************************************************************************
 *   Copyright (C) 2007-2008 by Harm van Eersel                            *
 *   Copyright (C) 2009 Tim Vandermeersch                                  *
 *   Copyright (C) 2018 Hendrik Vennekate                                  *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.         *
 ***************************************************************************/

#include <fstream>

#include <QtGui>
#include <QToolBar>
#include <QMessageBox>
#include <QFileDialog>
#include <QStatusBar>
#include <QProgressBar>
#include <QPrintPreviewDialog>
#include <QPageSetupDialog>
#include <QPrinter>
#include <QDockWidget>
#include <QUndoView>
#include "fileformatfilters.h"
#include "errormessage.h"
#include <QComboBox>
#include <QLineEdit>
#include <QMenuBar>
#include <actions/lineupaction.h>

#include <QToolTip>
#include <propertiesdock.h>
#include <settingsfacade.h>

#include "mainwindow.h"

#include "molview.h"
#include "fileio.h"
#include "programversion.h"
#include "indicator.h"
#include "obabelifaceloader.h"
#include "releasenotesdialog.h"
#include "settingsdialog.h"
#include "wikiquerywidget.h"
#include "constants.h"
#include "librarytoolbox.h"
#include "settingsitem.h"
#include "actioncontainer.h"
#include "sumformulaindicator.h"

#ifdef THIRD_PARTY_LICENSES
#include "licensedialog.h"
#endif


#define PROGRAM_NAME "Molsketch"

#define MSK_MSM_FORMATS "Molsketch (*.msk *.msm)"
#define MSK_FORMAT "Molsketch (*.msk)"
#define GRAPHIC_FILE_FORMATS "Scalable Vector Graphics (*.svg);;Portable Network Graphics (*.png);;Windows Bitmap (*.bmp);;Joint Photo Expert Group (*.jpeg)"
#define GRAPHIC_DEFAULT_FORMAT "Portable Network Graphics (*.png)"

#ifdef Q_OS_WINDOWS
#define OBABELOSSUFFIX ".dll"
#else
#define OBABELOSSUFFIX
#endif

const char EMPTY_FILENAME[] = "untitled.msk";
const char MSK_NATIVE_FORMAT[] = ".msk";
const char MSM_MOLECULE_FORMAT[] = ".msm";

using namespace Molsketch;

void setIconSizeOfAllToolBars(QObject* parent, QSize size) {
  foreach (QToolBar* bar, parent->findChildren<QToolBar*>())
    bar->setIconSize(size);
}

MainWindow::MainWindow()
  : MainWindow(new ApplicationSettings(SettingsFacade::persistedSettings(new QSettings)))
{}

MainWindow::MainWindow(ApplicationSettings *appSetttings)
  : m_autoSaveTimer(new QTimer(this)),
    settings(appSetttings),
    obabelLoader(new OBabelIfaceLoader(this))
{
  setAttribute(Qt::WA_DeleteOnClose);
  settings->setParent(this);
  setWindowIcon(QIcon(":/images/molsketch.svg"));

  m_molView = MolView::createView(const_cast<const ApplicationSettings*>(settings)->settingsFacade().cloneTransiently());
  setCentralWidget(m_molView);
  connect(m_molView->scene()->stack(), &QUndoStack::cleanChanged, this, &MainWindow::cleanChanged);

  actionContainer = new ActionContainer(m_molView, this);
  createFileMenuAndToolBar();

  menuBar()->addMenu(actionContainer->createEditMenu(this));
  addToolBar(actionContainer->createEditToolBar(this));

  auto viewMenu = actionContainer->createViewMenu(this);
  menuBar()->addMenu(viewMenu);
  addToolBar(actionContainer->createZoomToolBar(this));

  addToolBar(actionContainer->createDrawingToolBar(m_molView->scene(), this));
  addToolBar(actionContainer->createModifyToolBar(m_molView->scene(), this));
  addToolBar(actionContainer->createAlignmentToolBar(m_molView->scene(), obabelLoader, this));
  setIconSizeOfAllToolBars(this,
#ifdef __ANDROID__
                        QSize(48,48)
#else
                        QSize(22,22)
#endif
                        );
  actionContainer->addContextMenuActions(m_molView->scene());

  createHelpMenu();

  auto libraryDock = new LibraryToolBox(settings->libraries()->get());
  connect(settings->libraries(), SIGNAL(updated(QStringList)), libraryDock, SLOT(rebuildLibraries(QStringList)));
  addDockWidget(Qt::LeftDockWidgetArea, libraryDock);

  auto wikiQueryWidget = new WikiQueryWidget(obabelLoader, settings->wikiQueryUrl()->get(), this);
  addDockWidget(Qt::LeftDockWidgetArea, wikiQueryWidget);
  connect(settings->wikiQueryUrl(), &StringSettingsItem::updated, wikiQueryWidget, &WikiQueryWidget::setQueryUrl);

  auto propertiesDock = new Molsketch::PropertiesDock(m_molView);
  addDockWidget(Qt::LeftDockWidgetArea, propertiesDock);
  connect(m_molView->scene(), &MolScene::selectionChanged, propertiesDock, &PropertiesDock::selectionChanged);
  emit m_molView->scene()->selectionChanged();

  // Undo history: shows every editing step; clicking an entry returns to that state
  auto historyDock = new QDockWidget(tr("Edit history"), this);
  historyDock->setObjectName("edit-history-dock");
  auto undoView = new QUndoView(m_molView->scene()->stack(), historyDock);
  undoView->setEmptyLabel(tr("<initial state>"));
  historyDock->setWidget(undoView);
  addDockWidget(Qt::RightDockWidgetArea, historyDock);
  historyDock->hide();

  // Page (paper) shown on the canvas
  m_molView->scene()->setPageLayout(settings->pageLayout());
  m_molView->scene()->setPageFrameVisible(settings->pageFrameVisible());
  auto pageFrameAction = new QAction(tr("Show &Page"), this);
  pageFrameAction->setCheckable(true);
  pageFrameAction->setChecked(settings->pageFrameVisible());
  pageFrameAction->setStatusTip(tr("Show the page that is printed (real size: a bond is 5.08 mm, as in the ACS style)"));
  connect(pageFrameAction, &QAction::toggled, this, [this](bool visible) {
    m_molView->scene()->setPageFrameVisible(visible);
    settings->setPageFrameVisible(visible);
  });
  viewMenu->addSeparator();
  viewMenu->addAction(pageFrameAction);

  // Show/hide the panels from the View menu
  viewMenu->addSeparator();
  for (auto dock : findChildren<QDockWidget*>(QString(), Qt::FindDirectChildrenOnly))
    viewMenu->addAction(dock->toggleViewAction());

  createStatusBar();
  createToolBarContextMenuOptions();

  readSettings();
  setCurrentFile("");
  connect(m_autoSaveTimer, SIGNAL(timeout()), this, SLOT(autoSave()));

  show();
}

QMenu *MainWindow::createPopupMenu() // TODO outsource
{
  QMenu* popupMenu = QMainWindow::createPopupMenu();
  if (!popupMenu) return popupMenu;
  popupMenu->addSeparator();
  QMenu *buttonStyleMenu = new QMenu(tr("Toolbar style"), popupMenu);
  buttonStyleMenu->addActions(toolBarTextsAndIcons->actions());
  popupMenu->addMenu(buttonStyleMenu);
  return popupMenu;
}

void MainWindow::closeEvent(QCloseEvent *event)
{
  if (!maybeSave()) {
    event->ignore();
    return;
  }
  saveWindowProperties();
  event->accept();
  deleteLater();
}

void MainWindow::newFile() {
  new MainWindow();
}

void MainWindow::open()
{
  const QStringList filters = FileFormatFilters::openFilters(MSK_MSM_FORMATS, obabelLoader->inputFormats());
  QString selectedFilter = settings->getLastOpenFilter();
  if (!filters.contains(selectedFilter)) selectedFilter = filters.first(); // "All supported files"
  QString fileName = QFileDialog::getOpenFileName(this,
                                                  tr("Open"),
                                                  settings->lastPath(),
                                                  filters.join(";;"),
                                                  &selectedFilter);
  if (fileName.isEmpty()) return;
  settings->setLastOpenFilter(selectedFilter);

  openFile(fileName);
}

namespace {
  // Why a file cannot be read or written, in user terms (empty if no obvious reason).
  QString fileProblem(const QString &fileName, bool forWriting) {
    const QFileInfo info(fileName);
    if (!forWriting) {
      if (!info.exists()) return MainWindow::tr("The file does not exist (anymore).");
      if (!info.isReadable()) return MainWindow::tr("You do not have permission to read this file.");
      return QString();
    }
    const QFileInfo folder(info.absolutePath());
    if (!folder.exists()) return MainWindow::tr("The folder \"%1\" does not exist.").arg(QDir::toNativeSeparators(folder.absoluteFilePath()));
    if (info.exists() && !info.isWritable()) return MainWindow::tr("The file is write-protected or opened by another program.");
    if (!info.exists() && !folder.isWritable()) return MainWindow::tr("You do not have permission to write to this folder.");
    return QString();
  }

  QString displayName(const QString &fileName) {
    return QFileInfo(fileName).fileName();
  }
}

void MainWindow::readToSceneUsingOpenBabel(const QString& fileName) {
  std::ifstream inputFileStream(fileName.toStdString());
  if (!inputFileStream.is_open()) {
    ErrorMessage::show(this,
                       tr("Could not open \"%1\".").arg(displayName(fileName)) + " " + fileProblem(fileName, false),
                       tr("Check that the file exists and that you may read it, then try again."),
                       QDir::toNativeSeparators(fileName));
    return;
  }

  Molecule* mol = obabelLoader->loadFile(&inputFileStream,
                                         fileName.toStdString(),
                                         settings->bondLength()->get()); // TODO add coordinates if format does not supply them (e.g. InChI)
  if (!mol) {
    if (obabelLoader->inputFormats().isEmpty())
      ErrorMessage::show(this,
                         tr("Could not open \"%1\": OpenBabel, which is needed for this file type, is not available.").arg(displayName(fileName)),
                         tr("Check the OpenBabel settings in File > Preferences > Open Babel, or open a Molsketch (*.msk) file instead."),
                         QDir::toNativeSeparators(fileName));
    else
      ErrorMessage::show(this,
                         tr("OpenBabel could not read \"%1\".").arg(displayName(fileName)),
                         tr("The file may be damaged, contain no molecule, or have a file extension that does not match its content. "
                            "Try saving it in another format (e.g. MDL MOL) in the program that created it."),
                         QDir::toNativeSeparators(fileName));
    return;
  }

  // TODO encapsulate access to scene
  for(auto molecule : mol->split()) m_molView->scene()->addItem(molecule);
  delete mol;
}

void MainWindow::openFile(const QString& fileName) {
  if (isWindowModified() || !windowFilePath().isEmpty()) {
    (new MainWindow())->openFile(fileName);
    return;
  }

  settings->setLastPath(QFileInfo(fileName).path());
  auto reportMskProblem = [this, &fileName](const QString &problem) {
    if (problem.isEmpty()) return;
    ErrorMessage::show(this,
                       tr("Could not read \"%1\" completely.").arg(displayName(fileName)),
                       tr("The file may be damaged or have been written by an incompatible program. "
                          "Anything shown may be incomplete; save under a new name to keep what could be read."),
                       QDir::toNativeSeparators(fileName) + "\n" + problem);
  };
  if (fileName.endsWith(MSM_MOLECULE_FORMAT)) {
    QMessageBox::warning(this, tr("Molecule"), tr("File is an individual molecule,\nif you want to save it, use the molecule properties!"));
    reportMskProblem(readMskFile(fileName, m_molView->scene()));
  } else {
    if (fileName.endsWith(MSK_NATIVE_FORMAT)) reportMskProblem(readMskFile(fileName, m_molView->scene()));
    else readToSceneUsingOpenBabel(fileName);
    setCurrentFile(fileName);
  }

}

bool MainWindow::saveFile(const QString& fileName) {
  if (fileName.endsWith(".msk")) {
      if (!writeMskFile(fileName, m_molView->scene())) {
        ErrorMessage::show(this,
                           tr("Could not save \"%1\".").arg(displayName(fileName)) + " " + fileProblem(fileName, true),
                           tr("Your drawing has not been saved. Use File > Save As... to save it under another name or in another folder."),
                           QDir::toNativeSeparators(fileName));
        return false;
      }
  } else {
    bool threeD = QMessageBox::question(this, tr("Save as 3D?"), tr("Save as three dimensional coordinates?")) == QMessageBox::Yes;
    auto scene = m_molView->scene();
    std::ofstream output(fileName.toStdString());
    if (!output.is_open()) {
      ErrorMessage::show(this,
                         tr("Could not save \"%1\".").arg(displayName(fileName)) + " " + fileProblem(fileName, true),
                         tr("Your drawing has not been saved. Use File > Save As... to save it under another name or in another folder."),
                         QDir::toNativeSeparators(fileName));
      return false ;
    }
    if (!obabelLoader->saveFile(&output,
                                fileName.toStdString(),
                                scene->molecules(),
                                threeD,
                                scene->settings()->autoAddHydrogen(),
                                scene->settings()->bondLength()->get())) {
      ErrorMessage::show(this,
                         tr("OpenBabel could not save \"%1\" in this format.").arg(displayName(fileName)),
                         tr("Your drawing has not been saved in this format. Save it as a Molsketch file (*.msk) to keep all of it, "
                            "or try another format such as MDL MOL. Check the OpenBabel settings in File > Preferences > Open Babel."),
                         QDir::toNativeSeparators(fileName));
      return false ;
    }
  }
  m_molView->scene()->stack()->setClean();
  setCurrentFile(fileName);
  return true ;
}

bool MainWindow::save()
{
  if (windowFilePath().isEmpty()) return saveAs();
  return saveFile(windowFilePath());
}

bool MainWindow::autoSave()
{
  if(!isWindowModified()) return true;
  // The backup is always written in Molsketch's own format, next to the document
  // (e.g. "drawing.backup.msk"), or as "untitled.backup.msk" in the home folder.
  // This keeps everything in the drawing (arrows, text, ...), does not need
  // OpenBabel, and never interrupts the user with questions.
  const QFileInfo document(windowFilePath());
  const QString backupFile = document.exists()
      ? QDir(document.absolutePath()).filePath(document.completeBaseName() + ".backup.msk")
      : QDir::home().filePath("untitled.backup.msk");
  const bool saved = writeMskFile(backupFile, m_molView->scene());
  statusBar()->showMessage(saved ? tr("Document autosaved")
                                 : tr("Autosave failed! Could not write '%1'.").arg(QDir::toNativeSeparators(backupFile)),
                           10000);
  return saved;
}

bool MainWindow::saveAs() {
  const QStringList supportedFormats = FileFormatFilters::saveFilters(MSK_FORMAT, obabelLoader->outputFormats());
  QString filter = settings->getLastSaveFilter();
  if (!supportedFormats.contains(filter)) filter = MSK_FORMAT;
  QString fileName = QFileDialog::getSaveFileName(this,
                                                  tr("Save as"),
                                                  settings->lastPath(),
                                                  supportedFormats.join(";;"),
                                                  &filter);
  if (fileName.isEmpty()) return false;
  settings->setLastSaveFilter(filter);
  // Without an extension, the format cannot be determined: use the selected file type's
  const QStringList filterExtensions = FileFormatFilters::extensions(filter);
  if (QFileInfo(fileName).suffix().isEmpty() && !filterExtensions.isEmpty())
    fileName += "." + filterExtensions.first();

  settings->setLastPath(QFileInfo(fileName).path());

  qDebug() << "Trying to save as " << fileName << "\n";

  return saveFile(fileName);
}

bool MainWindow::exportDoc()
{
  // Getting the filename
  QString filter = GRAPHIC_DEFAULT_FORMAT;
  QString fileName = QFileDialog::getSaveFileName(this,tr("Export"), settings->lastPath(), tr(GRAPHIC_FILE_FORMATS), &filter);

  // Abort if filename is empty
  if (fileName.isEmpty()) return false;

  // Save accessed path
  settings->setLastPath(QFileInfo(fileName).path());

  // Finding the right extension
  if (QFileInfo(fileName).suffix().isEmpty())
  {
    int index = filter.indexOf(QRegularExpression("\\*."));
    filter = filter.remove(0, index + 1);
    index = filter.indexOf(QRegularExpression("( \\*.)|(\\))"));
    if (index > 0) filter.truncate(index);
    fileName = fileName + filter;
  }
  qDebug() << "Trying to export as " << fileName << "\n";

  settings->setLastPath(QFileInfo(fileName).path());

  // Try to export the file
  if (fileName.endsWith(".svg")) return Molsketch::saveToSVG(fileName, m_molView->scene());

  if (!Molsketch::exportFile(fileName,m_molView->scene(), settings->pixelScalingFactor())) {
    const QString problem = fileProblem(fileName, true);
    ErrorMessage::show(this,
                       tr("Could not export \"%1\".").arg(displayName(fileName)) + " " + problem,
                       problem.isEmpty()
                         ? tr("Use one of the image types offered in the export dialog (PNG, JPEG, BMP or SVG). "
                              "If the drawing is very large, reduce \"Scaling for bitmap export\" in File > Preferences.")
                         : tr("Choose another name or folder and export again."),
                       QDir::toNativeSeparators(fileName));
    return false;
  }
  return true;
}

void MainWindow::paintSceneOn (QPrinter *printer) {
  Molsketch::printFile(*printer,m_molView->scene());
}

bool MainWindow::print()
{
  QPrinter printer(QPrinter::HighResolution);
  printer.setPageLayout(m_molView->scene()->pageLayout()); // the page shown on the canvas
  printer.setFullPage(true);
  QPrintPreviewDialog printPreview(&printer, this);
  connect(&printPreview, SIGNAL(paintRequested(QPrinter * )), this, SLOT(paintSceneOn(QPrinter *)));

  printPreview.exec ();
  return true;
}

void MainWindow::cleanChanged(bool clean) {
  setWindowModified(!clean);
}

void MainWindow::setToolButtonStyle(QAction *styleAction)
{
  if (!styleAction) return;
  QMainWindow::setToolButtonStyle((Qt::ToolButtonStyle) styleAction->data().toInt());
}

void MainWindow::about()
{
  QString version(settings->currentVersion().toString()), versionNick(settings->versionNick());
  QMessageBox::about(this, tr("About"),
                     tr("<h3>About Molsketch</h3>\n"
                        "<h4>Version: %1 -- %2</h4>\n"
                        "<p>Molsketch is a program for drawing molecular structures developed by Harm van Eersel at the "
                        "<a href=\"http://www.tue.nl\">Eindhoven University of Technology</a>.</p>\n"
                        "<p>For more info check <A href=\"http://molsketch.sourceforge.net\">http://molsketch.sourceforge.net</a>.</p>\n"
                        "<p>It is <a href=\"http://www.gnu.org/philosophy/free-sw.html\">free software</a> and available under "
                        "the <a href=\"https://www.gnu.org/licenses/old-licenses/gpl-2.0.html\">GNU GPL version 2</a> or later versions of the GPL.</p>\n"
                        "<p>Special thanks to: <ul>\n"
                        "<li>Prof. Dr. H. Zantema (coach of the initial version)</li>\n"
                        "<li>Davy van der Vaart (tester)</li>\n"
                        "<li>Frans Visscher (tester)</li>\n"
                        "<li>Carsten Niehaus (reviewer)</li>\n"
                        "</ul></p>\n"
                        "<p>Copyright 2007 - 2008, Harm van Eersel</p>\n"
                        "<p>Copyright 2009 Tim Vandermeersch</p>\n"
                        "<p>Maintenance since 12/2014: Hendrik Vennekate</p>"
                        "<h3>Translations</h3>"
                        "<table>"
                        "<tr><td>Greek</td><td> - </td><td>Alexander Ploumistos</td></tr>"
                        "<tr><td>Chinese</td><td> - </td><td>Wensi Vennekate</td></tr>"
                        "</table>").arg(version).arg(versionNick));
}

void MainWindow::showReleaseNotes() {
  ReleaseNotesDialog().exec();
}

void MainWindow::createHelpMenu() {
  menuBar()->addSeparator();
  auto helpMenu = menuBar()->addMenu(tr("&Help"));
  helpMenu->addActions(QList<QAction*>{
                         ActionContainer::generateAction("", "", tr("Submit &Bug..."),"", tr("Open the browser with the bug tracker"), this, &MainWindow::submitBug),
                         ActionContainer::generateAction("", "", tr("YouTube channel..."), "", tr("Open the browser with the YouTube channel page"), this, &MainWindow::goToYouTube),
                         ActionContainer::generateAction("help-about", ":icons/help-about.svg", tr("&About..."), "", tr("Show the application's About box"), this, &MainWindow::about),
                         ActionContainer::generateAction("", "", tr("Show release notes..."), "", tr("Show the entire release notes list for all versions of Molsketch"), this, &MainWindow::showReleaseNotes)
                       });

  auto aboutQtAction = ActionContainer::generateAction("", "", tr("About &Qt..."), "", tr("Show the Qt library's About box"), this);
  connect(aboutQtAction, SIGNAL(triggered()), qApp, SLOT(aboutQt()));
  helpMenu->addAction(aboutQtAction);
#ifdef THIRD_PARTY_LICENSES
  auto thirdPartyLicensesAction = ActionContainer::generateAction("", "", tr("Third-party licenses..."), "", tr("Show licenses of included libraries"), this);
  auto licenseDialog = new LicenseDialog(this);
  connect(thirdPartyLicensesAction, SIGNAL(triggered()), licenseDialog, SLOT(exec()));
  helpMenu->addAction(thirdPartyLicensesAction);
#endif
}

void MainWindow::createFileMenuAndToolBar() {
  auto newAction = ActionContainer::generateAction("document-new", ":icons/document-new.svg", tr("&New"), tr("Ctrl+N"), tr("Create a new file"), this, &MainWindow::newFile);
  auto openAction = ActionContainer::generateAction("document-open", ":icons/document-open.svg", tr("&Open..."), tr("Ctrl+O"), tr("Open an existing file"), this, &MainWindow::open);
  auto saveAction = ActionContainer::generateAction("document-save", ":icons/document-save.svg", tr("&Save"), tr("Ctrl+S"), tr("Save the document to disk"), this, &MainWindow::save);
  auto exportAction = ActionContainer::generateAction("document-export", ":icons/document-export.svg", tr("&Export..."), tr("Ctrl+E"), tr("Export the current document as a picture"), this, &MainWindow::exportDoc);
  auto printAction = ActionContainer::generateAction("document-print", ":icons/document-print.svg", tr("&Print..."), tr("Ctrl+P"), tr("Print the current document"), this, &MainWindow::print);

  auto fileMenu = menuBar()->addMenu(tr("&File"));
  fileMenu->addActions(QList<QAction*>{ newAction, openAction, saveAction,
                        ActionContainer::generateAction("document-save-as", ":icons/document-save-as.svg", tr("Save &As..."), tr("Ctrl+Shift+S"), tr("Save the document under a new name"), this, &MainWindow::saveAs)});
  fileMenu->addSeparator();
  auto pageSetupAction = new QAction(tr("Page Set&up..."), this);
  pageSetupAction->setStatusTip(tr("Choose the paper size, orientation and margins (shown as the page on the canvas)"));
  connect(pageSetupAction, &QAction::triggered, this, &MainWindow::pageSetup);
  fileMenu->addActions({ exportAction, pageSetupAction, printAction });
  fileMenu->addSeparator();
  fileMenu->addAction(ActionContainer::generateAction("preferences-system", ":icons/preferences-system.svg", tr("Pre&ferences..."), "Ctrl+,", tr("Edit your preferences"), this, &MainWindow::editPreferences)
        );
  fileMenu->addSeparator();
  fileMenu->addAction(ActionContainer::generateAction("application-exit", ":icons/application-exit.svg", tr("E&xit"), tr("Ctrl+Q"), tr("Exit the application"), this, &MainWindow::close));

  auto fileToolBar = addToolBar(tr("File"));
  fileToolBar->setObjectName("file-toolbar");
  fileToolBar->addAction(newAction);
  fileToolBar->addAction(openAction);
  fileToolBar->addAction(saveAction);
  fileToolBar->addAction(exportAction);
  fileToolBar->addAction(printAction);
}

void MainWindow::createStatusBar()
{
#ifdef __ANDROID__
  QFont statusFont(statusBar()->font());
  statusFont.setPixelSize(12);
  statusBar()->setFont(statusFont);
#endif

  // Zoom level: shows the current zoom and lets the user pick or type one
  auto zoomBox = new QComboBox(statusBar());
  zoomBox->setObjectName("zoom-box");
  zoomBox->setEditable(true);
  zoomBox->setInsertPolicy(QComboBox::NoInsert);
  zoomBox->setToolTip(tr("Zoom level (pick a value or type a percentage)"));
  for (int percent : {25, 50, 75, 100, 150, 200, 400, 800})
    zoomBox->addItem(QString("%1%").arg(percent), percent / 100.);
  zoomBox->addItem(tr("Fit"), 0.); // 0: fit the drawing into the window
  zoomBox->setMinimumContentsLength(6);
  auto showZoom = [zoomBox](qreal factor) { zoomBox->setEditText(QString("%1%").arg(qRound(factor * 100))); };
  auto applyZoom = [this, zoomBox, showZoom](const QString &text) {
    const int index = zoomBox->findText(text);
    if (index >= 0 && zoomBox->itemData(index).toDouble() == 0.) { m_molView->zoomFit(); return; }
    bool ok = false;
    const double percent = QString(text).remove('%').trimmed().toDouble(&ok);
    if (ok && percent > 0) m_molView->setZoom(percent / 100.);
    else showZoom(m_molView->zoomFactor()); // invalid input: show the current zoom again
  };
  connect(zoomBox, QOverload<int>::of(&QComboBox::activated), this, [zoomBox, applyZoom](int index) { applyZoom(zoomBox->itemText(index)); });
  connect(zoomBox->lineEdit(), &QLineEdit::editingFinished, this, [zoomBox, applyZoom] { applyZoom(zoomBox->currentText()); });
  connect(m_molView, &MolView::zoomChanged, zoomBox, showZoom);
  showZoom(m_molView->zoomFactor());
  statusBar()->addPermanentWidget(zoomBox);

  Indicator *openBabelIndicator = new Indicator(tr("OpenBabel"), statusBar());
  openBabelIndicator->setToolTip(tr("Indicates if OpenBabel was found and could be loaded.\n"
                                    "Can be installed using the installer."));
  Indicator *inchiIndicator = new Indicator(tr("InChI"), statusBar());
  inchiIndicator->setToolTip(tr("Indicates if InChI format support is available.\n"
                                "Can be installed using the installer."));

  Indicator *gen2dIndicator = new Indicator(tr("gen2d"), statusBar());
  gen2dIndicator->setToolTip(tr("Indicates if 'gen2d' of OpenBabel is available.\n"
                                "Required for structure optimization."));

  connect(settings, SIGNAL(changedObabelIfacePath(QString)), obabelLoader, SLOT(reloadObabelIface(QString)));
  connect(settings, SIGNAL(changeObabelFormatsPath(QString)), obabelLoader, SLOT(setObabelFormats(QString)));
  connect(obabelLoader, SIGNAL(obabelIfaceAvailable(bool)), openBabelIndicator, SLOT(setMode(bool)));
  connect(obabelLoader, SIGNAL(inchiAvailable(bool)), inchiIndicator, SLOT(setMode(bool)));
  connect(obabelLoader, SIGNAL(optimizeAvailable(bool)), gen2dIndicator, SLOT(setMode(bool)));
  statusBar()->addPermanentWidget(openBabelIndicator);
  statusBar()->addPermanentWidget(inchiIndicator);
  statusBar()->addPermanentWidget(gen2dIndicator);
  auto sumFormulaIndicator = new SumFormulaIndicator(m_molView->scene(), this);
  connect(m_molView->scene(), &MolScene::selectionChanged, sumFormulaIndicator, &SumFormulaIndicator::updateSumFormula);
  statusBar()->addWidget(sumFormulaIndicator);
  obabelLoader->reloadObabelIface(settings->obabelIfacePath());
  obabelLoader->setObabelFormats(settings->obabelFormatsPath());
}

void MainWindow::createToolBarContextMenuOptions()
{
  toolBarTextsAndIcons = new QActionGroup(this);
  toolBarTextsAndIcons->addAction(tr("Icons"))->setData(Qt::ToolButtonIconOnly);
  toolBarTextsAndIcons->addAction(tr("Texts"))->setData(Qt::ToolButtonTextOnly);
  toolBarTextsAndIcons->addAction(tr("Texts under icons"))->setData(Qt::ToolButtonTextUnderIcon);
  toolBarTextsAndIcons->addAction(tr("Texts besides icons"))->setData(Qt::ToolButtonTextBesideIcon);
  toolBarTextsAndIcons->addAction(tr("System default"))->setData(Qt::ToolButtonFollowStyle);
  QMainWindow::setToolButtonStyle(settings->getToolButtonStyle());
  for(QAction* action : toolBarTextsAndIcons->actions())
  {
    action->setCheckable(true);
    if (toolButtonStyle() == action->data())
      action->setChecked(true);
  }
  connect(toolBarTextsAndIcons, SIGNAL(triggered(QAction*)), this, SLOT(setToolButtonStyle(QAction*)));
}

void MainWindow::readSettings()
{
  resize(settings->getWindowSize());
  restoreState(settings->windowState());
  readPreferences();
}

void MainWindow::readPreferences() {
  m_autoSaveTimer->setInterval(settings->autoSaveInterval());
  m_autoSaveTimer->start();
  m_molView->scene()->update();
}

void MainWindow::saveWindowProperties()
{
  settings->setWindowSize(size());
  settings->setToolButtonStyle(toolButtonStyle());
  settings->setWindowState(saveState());
}


bool MainWindow::maybeSave() {
  if (!isWindowModified()) return true;

  QMessageBox::StandardButton ret =
      QMessageBox::warning(this,tr(PROGRAM_NAME),
                           tr("This document has been modified.\n"
                              "Do you want to save your changes?"),
                           QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
  switch (ret) {
    case QMessageBox::Save: return save();
    case QMessageBox::Discard: return true;
    case QMessageBox::Cancel:
    default: return false;
  }
}

void MainWindow::setCurrentFile(const QString &fileName)
{
  // Synthesizing the correct name
  setWindowFilePath(fileName);
  QString shownName;
  if (fileName.isEmpty())
    shownName = tr(EMPTY_FILENAME);
  else
    shownName = QFileInfo(fileName).fileName();

  // Setting the windowtitle
  setWindowTitle(tr("%1[*] - %2").arg(shownName).arg(tr(PROGRAM_NAME))); // TODO use windowFilePath instead
}

void MainWindow::pageSetup()
{
  QPrinter printer;
  printer.setPageLayout(m_molView->scene()->pageLayout());
  QPageSetupDialog dialog(&printer, this);
  if (dialog.exec() != QDialog::Accepted) return;
  m_molView->scene()->setPageLayout(printer.pageLayout());
  settings->setPageLayout(printer.pageLayout());
}

void MainWindow::editPreferences()
{
  SettingsDialog dialog(settings);
  connect(&dialog, SIGNAL(settingsChanged()), this, SLOT(readPreferences()));
  dialog.exec();
}

void MainWindow::submitBug() {
  QDesktopServices::openUrl(QUrl("http://sourceforge.net/tracker/?func=add&group_id=191562&atid=937880"));
}

void MainWindow::goToYouTube() {
  QDesktopServices::openUrl(QUrl("https://www.youtube.com/channel/UCIYnNzSnI9AHpB_c48BR7fQ"));
}

