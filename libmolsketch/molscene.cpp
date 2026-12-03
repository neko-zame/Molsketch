/***************************************************************************
 *   Copyright (C) 2007-2008 by Harm van Eersel                            *
 *   Copyright (C) 2009 Tim Vandermeersch                                  *
 *   Copyright (C) 2009 by Nicola Zonta                                    *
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

#include <iostream>

#include <QGraphicsSceneMouseEvent>
#include <QPainter>
#include <QClipboard>
#include <QApplication>
#include <QListWidgetItem>
#include <QTableWidgetItem>
#include <QKeyEvent>
#include <QUndoStack>
#include <QMenu>
#include <QProcess>
#include <QDir>
#include <QLibrary>
#include <QMessageBox>
#include <QSvgGenerator>
#include <QPushButton>
#include <QBuffer>
#include <QtMath>
#include <QDebug>
#include <QDockWidget>
#include <QInputDialog>
#include <QLabel>
#include <QMainWindow>
#include <QPair>
#include <QVBoxLayout>
#include <QMimeData>

#include "molscene.h"

#include "element.h"
#include "atom.h"
#include "bond.h"
#include "molecule.h"
#include "commands.h"
#include "TextInputItem.h"
#include "math2d.h"
#include "grid.h"
#include "molview.h"

#include "arrow.h"
#include "actions/abstractitemaction.h"
#include "actions/genericaction.h"

#include "frame.h"
#include "scenesettings.h"
#include "textitem.h"
#include "constants.h"
#include "settingsfacade.h"
#include "settingsitem.h"
#include "scenepropertieswidget.h"
#ifdef QT_DEBUG
#include "graphicsitem.h"
#endif

namespace Molsketch {

  const QString MolScene::mouseWheelForCyclingTools = "mouse-wheel-cycle-tools";

  using namespace Commands;

  struct MolScene::privateData
  {
    QGraphicsRectItem *selectionRectangle;
    TextInputItem *inputItem; // TODO this should be handled differently!
    Grid *grid;
    MolScene *scene;
    QUndoStack *stack;
    SceneSettings *settings;
    graphicsItem* dragItem;
    graphicsItem* hoverItem;
    // Bonds collected once per rendering pass (between drawBackground() and drawForeground()).
    // Every bond asks for all bonds of the scene when it is painted, and collecting them
    // via QGraphicsScene::items() for each bond made painting quadratic.
    QList<Bond*> renderPassBonds;
    int renderPassDepth = 0;
    // Kept across clear() (see MolScene::clear())
    bool gridVisible = false;
    bool pageFrameVisible = true;
    QPageLayout pageLayout{QPageSize(QPageSize::A4), QPageLayout::Portrait, QMarginsF(10, 10, 10, 10), QPageLayout::Millimeter};

    privateData(MolScene* scene, SceneSettings* settings)
      : privateData(new QUndoStack(scene), scene, settings)
    {
      connect(stack, SIGNAL(indexChanged(int)), scene, SIGNAL(documentChange()));
      connect(stack, SIGNAL(indexChanged(int)), scene, SLOT(update()));
      connect(stack, SIGNAL(indexChanged(int)), scene, SLOT(updateAll())) ;
    }

    privateData(QUndoStack *stack, MolScene *scene, SceneSettings *settings)
      : selectionRectangle(new QGraphicsRectItem),
        inputItem(new TextInputItem),
        grid(new Grid(settings)),
        scene(scene),
        stack(stack),
        settings(settings),
        dragItem(0),
        hoverItem(0)
    {
      inputItem->setFlags(inputItem->flags() & ~QGraphicsItem::ItemIsSelectable);
      selectionRectangle->setPen(QPen(Qt::blue,0,Qt::DashLine));
      selectionRectangle->setZValue(INFINITY);
    }

    ~privateData()
    {
      if (!grid->scene()) delete grid;
      if (!selectionRectangle->scene()) delete selectionRectangle;
      if (stack) stack->disconnect(); // Stack should be deleted by scene (it's a child anyway) as it may be transferred to new private data
    }

    bool gridOn() const { return gridVisible; }

    void moveDragItem(QGraphicsSceneDragDropEvent* event) {
      if (!dragItem) return;
      dragItem->moveItemBy(event->scenePos() - dragItem->boundingRect().center());
    }

    graphicsItem *findHoverItem(const QPointF& position) {
      auto itemsAtPosition = scene->items(position);
      if (itemsAtPosition.isEmpty()) return nullptr;
      if (!dynamic_cast<graphicsItem*>(itemsAtPosition.first())) return nullptr;

      qreal minDistance = INFINITY;
      graphicsItem *result = nullptr;
      for (auto item : itemsAtPosition) {
        auto gItem = dynamic_cast<graphicsItem*>(item);
        if (!gItem) continue;
        auto distance = gItem->distanceToClosestMoveablePoint(position);
        if (distance < minDistance) {
          minDistance = distance;
          result = gItem;
        }
      }
      return result;
    }

    void updateHoverItem(graphicsItem *newHoverItem) {
      if (hoverItem) {
        hoverItem->setHovering(false);
        hoverItem->unselectHoverPoint();
        hoverItem->update();
      }
      hoverItem = newHoverItem;
    }

    void highlightHoverItem(QGraphicsSceneMouseEvent *hoverEvent) {
      graphicsItem *newHoverItem = findHoverItem(hoverEvent->scenePos());
      if (newHoverItem != hoverItem) updateHoverItem(newHoverItem);
      if (hoverItem) {
        hoverItem->setHovering(true);
        hoverItem->selectHoverPoint(hoverEvent->scenePos());
        hoverItem->update();
      }
    }

    void cleanScene(const std::function<void (QGraphicsItem* item, QGraphicsItem* parent)> &addMoleculeParts,
                    const std::function<void (QGraphicsItem* item)> &cleanItem) {
      for (auto item : scene->items()) {
        auto molecule = dynamic_cast<Molecule*>(item);
        if (!molecule || !molecule->canSplit()) continue;
        auto subMolecules = molecule->split();
        auto parent = molecule->parentItem();
        for (auto subMolecule : subMolecules) addMoleculeParts(subMolecule, parent);
        cleanItem(molecule);
      }

      for (auto item : scene->items()) {
        auto molecule = dynamic_cast<Molecule*>(item);
        if (!molecule || !molecule->atoms().isEmpty()) continue;
        cleanItem(molecule);
      }
    }
  };

  MolScene::MolScene(QObject* parent)
    : MolScene(nullptr, parent)
  {}

  MolScene::MolScene(SceneSettings* settings, QObject *parent)
    : QGraphicsScene(parent),
      m_renderMode(RenderLabels),
      d(new privateData(this, nullptr == settings ? new SceneSettings(SettingsFacade::transientSettings(), this) : settings))
  {
    // The scrollable area follows the drawing (see updateSceneRect()) instead of a fixed 10000x10000 area
    connect(this, &QGraphicsScene::changed, this, &MolScene::updateSceneRect);
    // Atom labels depend on the atom font and (for their size) on the bond length: regenerate them on changes,
    // e.g. when a document's settings are read or the font is changed in the properties
    auto refreshLabels = [this] { for (auto atom : atoms()) atom->updateLabel(); };
    connect(d->settings->atomFont(), &FontSettingsItem::updated, this, refreshLabels);
    connect(d->settings->bondLength(), &DoubleSettingsItem::updated, this, [this, refreshLabels] { refreshLabels(); update(); updateSceneRect(); }); // page size depends on it
    updateSceneRect();
    connect(this, &MolScene::selectionChanged, this, &MolScene::selectionSlot);
    connect(QApplication::clipboard(), &QClipboard::dataChanged, this, &MolScene::clipboardChanged);
  }

  MolScene::~MolScene() {
    blockSignals(true);
    clearSelection();
    for(QObject *child : QObject::children())
      if (QAction *action = dynamic_cast<QAction*>(child))
        action->setChecked(false);
    delete d;
    blockSignals(false);
  }

  SceneSettings *MolScene::settings() const {
    return d->settings;
  }

  QWidget *MolScene::getPropertiesWidget() {
    auto result = new ScenePropertiesWidget(d->settings, d->stack);
    result->setEnabled(true);
    return result;
  }

  QString MolScene::mimeType()
  {
    return moleculeMimeType;
  }

  void MolScene::cut() {
    if (selectedItems().isEmpty()) return;
    copy();

    d->stack->beginMacro(tr("cutting items"));
    foreach (QGraphicsItem* selectedItem, selectedItems())
      ItemAction::removeItemFromScene(selectedItem);

    d->cleanScene([&](QGraphicsItem *item, QGraphicsItem *parent) {
      ItemAction::addItemToScene(item, this);
      if (parent) (new Commands::SetParentItem(item, parent))->execute();
    }, [] (QGraphicsItem * item) { ItemAction::removeItemFromScene(item); });

    d->stack->endMacro();
  }

  void MolScene::copy() {
    if (selectedItems().isEmpty()) return;
    QMimeData *mimeData = new QMimeData;

    QMap<Molecule*, QSet<Atom*>> partiallySelectedMolecules;
    QList<const graphicsItem*> items;
    for (auto item : selectedItems()) {
      if (auto atom = dynamic_cast<Atom*>(item)) {
        partiallySelectedMolecules[atom->molecule()] += atom;
      } else if (auto bond = dynamic_cast<Bond*>(item)) {
        (partiallySelectedMolecules[bond->molecule()] += bond->beginAtom()) += bond->endAtom();
      } else items << dynamic_cast<graphicsItem*>(item);
    }
    QList<Molecule*> temporaryMolecules;
    for (auto partiallySelectedMolecule : partiallySelectedMolecules.keys())
      temporaryMolecules << Molecule(*partiallySelectedMolecule,
                                     partiallySelectedMolecules[partiallySelectedMolecule])
                            .split();
    for (auto molecule : temporaryMolecules) items << molecule;
    mimeData->setData(moleculeMimeType, graphicsItem::serialize(items));
    for (auto molecule : temporaryMolecules) delete molecule;

    // add image
    QRectF selectionArea;
    for (auto item : selectedItems()) selectionArea |= item->boundingRect();
    QList<QGraphicsItem*> selectedList(selectedItems());
    clearSelection();
    // Render the clipboard image at high resolution, but limit its pixel count:
    // at a fixed 10x scale, a 1300x550 drawing became a ~70 megapixel (280 MB) image,
    // which took seconds to render and even longer to convert for the system
    // clipboard (application not responding on every copy/cut).
    const qreal maxClipboardImagePixels = 8e6;
    qreal imageScaling = 10;
    const qreal selectionPixels = selectionArea.width() * selectionArea.height();
    if (selectionPixels > 0)
      imageScaling = qMin(imageScaling, qSqrt(maxClipboardImagePixels / selectionPixels));
    mimeData->setImageData(renderImage(selectionArea, imageScaling));

    // add SVG
    mimeData->setData("image/svg+xml", toSvg());

    QApplication::clipboard()->setMimeData(mimeData);

    // restore selection
    foreach(QGraphicsItem* item, selectedList) item->setSelected(true);
  }

  void MolScene::paste() {
    const QMimeData *mimeData = QApplication::clipboard()->mimeData();
    if (!mimeData->hasFormat(moleculeMimeType)) return;
    QList<QGraphicsItem*> itemsToAdd;
    for (auto newItem : graphicsItem::deserialize(mimeData->data(moleculeMimeType))) {
      if (auto atom = dynamic_cast<Atom*>(newItem)) {
        newItem = new Molecule(QSet<Atom*>{atom}, {});
      }
      if (dynamic_cast<Bond*>(newItem)) continue;
      itemsToAdd << newItem;
    }
    if (itemsToAdd.empty()) {
      qWarning() << "No qualifying items to insert!";
      return;
    }

    d->stack->beginMacro(tr("Paste"));
    for(auto itemToInsert : itemsToAdd) ItemAction::addItemToScene(itemToInsert, this);
    d->cleanScene([&](QGraphicsItem *item, QGraphicsItem *parent) {
      ItemAction::addItemToScene(item, this);
      if (parent) (new Commands::SetParentItem(item, parent))->execute();
    }, [] (QGraphicsItem * item) { ItemAction::removeItemFromScene(item); });
    d->stack->endMacro();
  }

#ifdef QT_DEBUG
  void MolScene::debugScene()
  {
    qDebug() << "================= Scene debug =================";
    foreach(QGraphicsItem *item, items())
    {
      if (auto graphicsIt = dynamic_cast<graphicsItem*>(item)) {
        qDebug() << *graphicsIt;
      } else {
        qDebug() << "Item:" << item
                 << "Type:" << item->type()
                 << "Parent:" << (void*) item->parentItem()
                 << "Pos:"  << item->pos()
                 << "Scene Pos:" << item->scenePos()
                 << "Bounds:" << item->boundingRect()
                    ;
      }
    }
    qDebug() << "============== Undo stack debug ===============";
    qDebug() << "position:" << stack()->index();
    for (int i = 0 ; i < stack()->count() ; ++i)
    {
      const QUndoCommand* command = stack()->command(i);
      qDebug() << i << command << command->id() << command->text();
      // TODO expand macros, print more info on items that are operated on
    }
    qDebug() << "===============================================";
  }
#endif

  void MolScene::clear()
  {
    qDebug() << "Clearing scene";
    clearSelection();
    auto undoStack = d->stack; // TODO don't delete the privateData instead
    undoStack->clear();
    SceneSettings *settings = d->settings;
    const bool gridVisible = d->gridVisible, pageFrameVisible = d->pageFrameVisible;
    const QPageLayout pageLayout = d->pageLayout;
    d->stack = nullptr;
    delete d; // TODO this seems a little extreme and dangerous!
    QGraphicsScene::clear();
    d = new privateData(undoStack, this, settings);
    d->gridVisible = gridVisible;
    d->pageFrameVisible = pageFrameVisible;
    d->pageLayout = pageLayout;
    updateSceneRect();
  }

  QByteArray MolScene::toSvg()
  {
    QList<QGraphicsItem*> selList(selectedItems());
    clearSelection();
    QByteArray ba;
    QBuffer buffer(&ba);
    buffer.open(QBuffer::WriteOnly);
    QSvgGenerator svgGenerator;
    svgGenerator.setTitle(tr("MolsKetch Drawing"));
    // TODO svgGenerator.setDescription();
    QRectF bounds(itemsBoundingRect());
    svgGenerator.setSize(bounds.size().toSize()); // TODO round up
    svgGenerator.setViewBox(bounds);
    svgGenerator.setOutputDevice(&buffer);
    QPainter painter;
    painter.begin(&svgGenerator);
    render(&painter, bounds, bounds);
    painter.end();
    buffer.close();
    foreach(QGraphicsItem* item, selList) item->setSelected(true);
    return ba;
  }


  QImage MolScene::renderImage(const QRectF &rect, const qreal &scalingFactor)
  {
        QImage image(int(rect.width()) * scalingFactor,int(rect.height()) * scalingFactor, QImage::Format_RGB32);
        image.fill(QColor("white").rgb());

        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.scale(scalingFactor, scalingFactor);

        render(&painter,QRectF(0,0,rect.width(),rect.height()),rect);
        return image;
  }

  void MolScene::selectAll()
  {
        clearSelection();
        foreach (QGraphicsItem* item, items())
          if (!item->parentItem()) item->setSelected(true);
  }

  qreal MolScene::bondAngle() const {
    return d->settings->bondAngle()->get(); // TODO replace with signals/slots
  }

  MolScene::RenderMode MolScene::renderMode() const
  {
        return m_renderMode;
  }

  void MolScene::setRenderMode(MolScene::RenderMode mode)
  {
        m_renderMode = mode;
  }

  QPointF MolScene::snapToGrid(const QPointF &point, bool force)
  {
    if (!d->gridOn() && !force) return point;
    return d->grid->alignPoint(point);
  }

  bool MolScene::snappingToGrid() const
  {
    return d->gridOn();
  }

  bool MolScene::cyclingByMouseWheelEnaled() const
  {
    // Wheel events only reach the scene with Alt pressed (plain wheel pans, Ctrl+wheel
    // zooms; see MolView). Cycle tool options unless explicitly configured otherwise,
    // instead of interrupting the user with a configuration prompt.
    return d->settings->getMouseWheelMode() != SceneSettings::Zoom;
  }

  void MolScene::setGrid(bool on)
  {
    // The grid is painted as background (see drawBackground()), only where it is visible
    d->gridVisible = on;
    update();
  }

  XmlObjectInterface *MolScene::produceChild(const QString &childName, const QXmlStreamAttributes &attributes)
  {
    if (d->settings->xmlName() == childName) return d->settings;
    XmlObjectInterface *object = 0 ;
    if (Frame::xmlClassName() == childName) object = new Frame;
    if (Molecule::xmlClassName() == childName)  object = new Molecule;
    if (Arrow::xmlClassName() == childName) object = new Arrow;
    if (TextItem::xmlClassName() == childName) object = new TextItem;
    if (childName == "object")
    {
      auto type = attributes.value("type").toString();
      if (type == "ReactionArrow") object = new Arrow ;
      if (type == "MechanismArrow") object = new Arrow ;
    }
    if (auto item = dynamic_cast<QGraphicsItem*>(object))
      addItem(item) ;
    // Handle legacy error: there may be lone atoms
    if (Atom::xmlClassName() == childName) {
      auto atom = new Atom;
      addItem(new Molecule(QSet<Atom*>{atom}, {}));
      object = atom;
    }
    return object ;
  }

  QList<const XmlObjectInterface *> MolScene::children() const
  {
        QList<const XmlObjectInterface*> childrenList ;
        childrenList << d->settings;
        foreach(QGraphicsItem* item, items())
        {
          if (item && item->parentItem()) continue;
          XmlObjectInterface *object = dynamic_cast<XmlObjectInterface*>(item);
          if (object) childrenList << object;
        }
        return childrenList;
  }

  void MolScene::readAttributes(const QXmlStreamAttributes &attributes)
  {
    foreach(const QXmlStreamAttribute& attribute, attributes) // TODO remove
      setProperty(attribute.name().toLatin1(), attribute.value().toString());
    clear();
    d->settings->setFromAttributes(attributes);
  }

  QXmlStreamAttributes MolScene::xmlAttributes() const
  {
    QXmlStreamAttributes attributes;
    foreach (const QByteArray& name, dynamicPropertyNames()) // TODO handle int, double, bool appropriately
      attributes.append(name, property(name).toString());
    return attributes;
  }

  void MolScene::afterReadFinalization() {
    d->cleanScene([&](QGraphicsItem *item, QGraphicsItem *parent) { addItem(item); item->setParentItem(parent); },
    [&](QGraphicsItem *item) { delete item; });
  }

  Molecule* MolScene::moleculeAt(const QPointF &pos) {
        foreach(QGraphicsItem* item,items(pos))
          if (auto molecule = dynamic_cast<Molecule*>(item)) return molecule;
        return nullptr;
  }

  TextInputItem *MolScene::inputItem()
  {
    return d->inputItem;
  }

  QList<Atom *> MolScene::atoms() const
  {
    QList<Atom*> result;
    foreach(auto item, items())
    {
      Atom* atom = dynamic_cast<Atom*>(item);
      if (atom) result << atom;
    }
    return result;
  }

  QList<Molecule *> MolScene::molecules() const {
    QList<Molecule *> result;
    for (auto item : items())
      if (auto molecule = dynamic_cast<Molecule*>(item))
        result << molecule;
    return result;
  }

  QList<Bond *> MolScene::bonds() const {
    if (d->renderPassDepth > 0) return d->renderPassBonds;
    QList<Bond *> result;
    for (auto item : items())
      if (auto bond = dynamic_cast<Bond*>(item))
        result << bond;
    return result;
  }

  QRectF MolScene::contentRect() const {
    QRectF result;
    for (auto item : items())
      if (!item->parentItem() && item->isVisible() && dynamic_cast<graphicsItem*>(item))
        result |= item->sceneBoundingRect();
    return result;
  }

  qreal MolScene::millimetersPerUnit() const {
    static const qreal acsBondLengthMm = 25.4 * 14.4 / 72.; // 14.4 pt = 5.08 mm
    const qreal bondLength = d->settings->bondLength()->get();
    return acsBondLengthMm / (bondLength > 0 ? bondLength : 40.);
  }

  QRectF MolScene::pageRect() const {
    const QSizeF size = d->pageLayout.fullRect(QPageLayout::Millimeter).size() / millimetersPerUnit();
    return QRectF(QPointF(-size.width() / 2., -size.height() / 2.), size);
  }

  QRectF MolScene::printableRect() const {
    const QMarginsF margins = d->pageLayout.margins(QPageLayout::Millimeter) / millimetersPerUnit();
    return pageRect().marginsRemoved(margins);
  }

  QPageLayout MolScene::pageLayout() const {
    return d->pageLayout;
  }

  void MolScene::setPageLayout(const QPageLayout &layout) {
    d->pageLayout = layout;
    update();
    updateSceneRect();
  }

  bool MolScene::pageFrameVisible() const {
    return d->pageFrameVisible;
  }

  void MolScene::setPageFrameVisible(bool visible) {
    d->pageFrameVisible = visible;
    update();
    updateSceneRect();
  }

  void MolScene::updateSceneRect() {
    QRectF wanted = contentRect();
    if (d->pageFrameVisible || wanted.isEmpty()) wanted |= pageRect();
    const qreal margin = qMax(wanted.width(), wanted.height()) / 4. + 100.; // room to keep drawing around the content
    wanted.adjust(-margin, -margin, margin, margin);
    for (auto view : views())
      wanted |= view->mapToScene(view->viewport()->rect()).boundingRect();
    if (QApplication::mouseButtons() != Qt::NoButton)
      wanted |= sceneRect(); // never shrink while dragging (the view would jump)
    if (wanted != sceneRect()) setSceneRect(wanted);
  }

  void MolScene::drawBackground(QPainter *painter, const QRectF &rect) {
    QGraphicsScene::drawBackground(painter, rect);
    // Page frame and grid are shown on screen only, never in exported images, SVG or print
    if (painter->device() && painter->device()->devType() == QInternal::Widget) {
      if (d->pageFrameVisible) {
        painter->save();
        painter->fillRect(rect, QColor(0xe6, 0xe6, 0xe6));
        const QRectF page = pageRect();
        const qreal pixel = 1. / qMax(painter->worldTransform().m11(), 1e-6);
        painter->fillRect(page.translated(3 * pixel, 3 * pixel), QColor(0, 0, 0, 40)); // shadow
        painter->fillRect(page, Qt::white);
        painter->setPen(QPen(QColor(0xa0, 0xa0, 0xa0), 0));
        painter->drawRect(page);
        painter->setPen(QPen(QColor(0xc8, 0xc8, 0xc8), 0, Qt::DashLine));
        painter->drawRect(printableRect());
        painter->restore();
      }
      if (d->gridVisible) d->grid->draw(painter, rect);
    }
    if (d->renderPassDepth == 0) d->renderPassBonds = bonds(); // collect before marking the pass as active
    ++d->renderPassDepth;
  }

  void MolScene::drawForeground(QPainter *painter, const QRectF &rect) {
    QGraphicsScene::drawForeground(painter, rect);
    if (d->renderPassDepth > 0 && --d->renderPassDepth == 0) d->renderPassBonds.clear();
  }

  void MolScene::selectionSlot() {
    foreach(AbstractItemAction* itemAction, findChildren<AbstractItemAction*>())
      itemAction->setItems(selectedItems());
    emit copyAvailable(!selectedItems().empty());
  }

  void MolScene::clipboardChanged() {
    const QMimeData *clipboardContent = QApplication::clipboard()->mimeData();
    if (clipboardContent) qDebug() << "Clipboard types available:" << clipboardContent->formats();
    emit pasteAvailable(clipboardContent && clipboardContent->hasFormat(Molsketch::moleculeMimeType));
  }

  void MolScene::updateGrid(const QRectF& newSceneRect)
  {
    d->grid->update(newSceneRect);
  }

  Atom* MolScene::atomAt(const QPointF &pos) // TODO consider replacing with itemAt()
  {
    foreach(Atom* atom, atoms())
      if (atom->scenePos() == pos)
        return atom;
    return 0;
  }

  Atom* MolScene::atomNear(const QPointF &pos, qreal tolerance)
  {
    Atom* pickedAtom = atomAt(pos);
    if (pickedAtom) return pickedAtom;
    foreach(auto atom, atoms())
    {
      qreal newDistance = QLineF(atom->scenePos(), pos).length();
      if (newDistance < tolerance)
      {
          pickedAtom = atom;
          tolerance = newDistance;
      }
    }
    return pickedAtom;
  }

  Bond* MolScene::bondAt(const QPointF &pos)
  {
        foreach( QGraphicsItem* item, items(pos))
          if (item->type() == Bond::Type) return dynamic_cast<Bond*>(item);

        return 0;
  }

  void MolScene::updateAll()
  {
    invalidate() ;
    update() ;
  }

  void MolScene::keyPressEvent(QKeyEvent* keyEvent)
  {
    // execute default behaviour (needed for text tool)
    keyEvent->ignore();
    QGraphicsScene::keyPressEvent(keyEvent);
    update();
    if (keyEvent->isAccepted()) return;
    if (keyEvent->key() == Qt::Key_Escape)
    {
        keyEvent->accept();
        clearSelection();
        for (genericAction* action : sceneActions())
          if (action->isChecked())
            action->setChecked(false);
    }
  }

  void MolScene::contextMenuEvent(QGraphicsSceneContextMenuEvent *event)
  {
        QMenu contextMenu;
        qDebug() << "context menu";
        foreach(QGraphicsItem* qgItem, selectedItems()) {
          graphicsItem *item = dynamic_cast<graphicsItem*>(qgItem);
          if (!item) continue;
          item->prepareContextMenu(&contextMenu);
        }

        qDebug() << "-------- context menu for no of items:" << selectedItems().size();
        if (contextMenu.actions().empty()) return;
        contextMenu.exec(event->screenPos());
        event->accept();
  }

  void MolScene::mousePressEvent(QGraphicsSceneMouseEvent *event)
  {
    event->ignore();
    QGraphicsScene::mousePressEvent(event);
    if (event->isAccepted()) return;
    if (event->button() != Qt::LeftButton || event->modifiers()) return;
    d->selectionRectangle->setRect(QRectF(event->scenePos(), event->scenePos()));
    addItem(d->selectionRectangle);
    d->selectionRectangle->show();
    event->accept();
  }

  void MolScene::mouseMoveEvent(QGraphicsSceneMouseEvent *event)
  {
    event->ignore();
    QGraphicsScene::mouseMoveEvent(event);
    if (event->buttons() == Qt::NoButton) d->highlightHoverItem(event);
    if (event->isAccepted()) return;
    if (!d->selectionRectangle->scene()) return;
    if (!(event->buttons() & Qt::LeftButton)) return;
    d->selectionRectangle->setRect(QRectF(event->buttonDownScenePos(Qt::LeftButton), event->scenePos()));
    QPainterPath selectArea;
    selectArea.addRect(d->selectionRectangle->rect());
    setSelectionArea(selectArea);
    event->accept();
  }

  void MolScene::mouseReleaseEvent(QGraphicsSceneMouseEvent *event)
  {
    event->ignore();
    QGraphicsScene::mouseReleaseEvent(event);
    if(event->isAccepted()) return;
    if (event->button() != Qt::LeftButton) return;
    removeItem(d->selectionRectangle);
    event->accept();
  }

  void MolScene::dragEnterEvent(QGraphicsSceneDragDropEvent *event)
  {
    if (!event->mimeData() || !event->mimeData()->hasFormat(mimeType())) return;
    if (event->proposedAction() != Qt::CopyAction) return;
    event->accept();
    for (genericAction* action : sceneActions())
      action->setChecked(false);
    d->dragItem = new Molecule;
    QXmlStreamReader reader(event->mimeData()->data(mimeType()));
    reader >> *(d->dragItem);
    if (event->mimeData()->hasFormat(bondLengthMimeType)) {
      QDataStream in(event->mimeData()->data(bondLengthMimeType));
      qreal originalScaling;
      in >> originalScaling;
      qreal scaling = settings()->bondLength()->get() / originalScaling;
      if (qIsFinite(scaling) && scaling != 0.) d->dragItem->scale(scaling);
    }
    d->moveDragItem(event);
    addItem(d->dragItem); // TODO loop until stream is exhausted
    updateAll();
  }

  void MolScene::dragLeaveEvent(QGraphicsSceneDragDropEvent *event)
  {
    if (!d->dragItem) return;
    removeItem(d->dragItem);
    delete d->dragItem;
    d->dragItem = 0;
    event->accept();
  }

  void MolScene::dropEvent(QGraphicsSceneDragDropEvent *event)
  {
    if (!d->dragItem) return;
    event->accept();
    ItemAction::addItemToScene(d->dragItem, this, tr("insert molecule"));
  }

  void MolScene::dragMoveEvent(QGraphicsSceneDragDropEvent *event)
  {
    qDebug() << "drag moving:" << event->proposedAction();
    if (!d->dragItem) return;
    d->moveDragItem(event);
    event->accept();
  }

  void MolScene::wheelEvent(QGraphicsSceneWheelEvent *event)
  {
    // Zooming and panning are handled by MolView. Wheel events only reach the
    // scene with Alt pressed, for cycling tool options (see genericAction).
    event->ignore();
  }

  QString MolScene::xmlName() const { return xmlClassName(); }

  QString MolScene::xmlClassName() { return "molscene" ; }


  QUndoStack * MolScene::stack() const {
    return d->stack;
  }

  QList<genericAction *> MolScene::sceneActions() const
  {
    return findChildren<genericAction*>(QString(), Qt::FindDirectChildrenOnly);
  }
} // namespace
