/***************************************************************************
 *   Copyright (C) 2007-2008 by Harm van Eersel                            *
 *   Copyright (C) 2018 (updated) by Hendrik Vennekate                     *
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

#include "molview.h"

#include <QDebug>
#include <QGraphicsScene>
#include <QWheelEvent>
#include <QResizeEvent>
#include <QNativeGestureEvent>
#include <QApplication>
#include <QScrollBar>
#include <QtMath>
#include "molscene.h"
#include "scenesettings.h"

#include <QMenu>
#include <QToolBar>
#include <math.h>

const qreal SCALING_FACTOR = 2.;

namespace Molsketch {

  struct MolViewPrivate {
  };

  MolView::MolView(MolScene *scene)
    : QGraphicsView(scene),
      d_ptr(new MolViewPrivate)
  {
    setContextMenuPolicy(Qt::ActionsContextMenu);
    setMouseTracking(true);
    setAcceptDrops(true);
    setRenderHints(QPainter::Antialiasing);
    setResizeAnchor(QGraphicsView::AnchorViewCenter);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setStyleSheet("");
    setContextMenuPolicy(Qt::DefaultContextMenu);

    setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
    // the scrollable area includes what is visible, which changes with the zoom
    connect(this, &MolView::zoomChanged, this, [this] { if (auto molScene = this->scene()) molScene->updateSceneRect(); });
  }

  void MolView::resizeEvent(QResizeEvent *event) {
    QGraphicsView::resizeEvent(event);
    if (auto molScene = scene()) molScene->updateSceneRect();
  }

  MolView::~MolView() {}

  MolView *MolView::createView(SettingsFacade *sceneSettingsFacade) {
    MolScene *scene = new MolScene(new SceneSettings(sceneSettingsFacade));
    MolView *view = new MolView(scene);
    scene->setParent(view);
    return view;
  }

  void MolView::zoomIn() {
    scaleView(SCALING_FACTOR);
  }

  void MolView::zoomOut() {
    scaleView(1./SCALING_FACTOR);
  }

  void MolView::zoomReset() {
    setZoom(1.);
  }

  void MolView::zoomFit() {
    if (!scene()) return;
    const QRectF content = scene()->itemsBoundingRect();
    if (content.isEmpty()) return;
    fitInView(content.adjusted(-10, -10, 10, 10), Qt::KeepAspectRatio);
    const qreal fitted = zoomFactor();
    if (fitted < minimumZoom || fitted > maximumZoom) setZoom(fitted); // clamps
    else emit zoomChanged(fitted);
  }

  qreal MolView::zoomFactor() const {
    return transform().m11();
  }

  void MolView::scaleView(qreal scaleFactor) {
    const qreal current = zoomFactor();
    const qreal target = qBound(minimumZoom, current * scaleFactor, maximumZoom);
    if (qFuzzyCompare(target, current)) return;
    scale(target / current, target / current); // anchored under the mouse
    emit zoomChanged(zoomFactor());
  }

  void MolView::setZoom(qreal factor) {
    factor = qBound(minimumZoom, factor, maximumZoom);
    const QPointF center = mapToScene(viewport()->rect().center());
    setTransform(QTransform::fromScale(factor, factor));
    centerOn(center);
    emit zoomChanged(zoomFactor());
  }

  void MolView::wheelEvent(QWheelEvent *event) {
    // Ctrl + wheel zooms. Touchpad pinch gestures are delivered this way on Windows
    // (and through WSLg), so pinching zooms as well.
    if (event->modifiers() & Qt::ControlModifier) {
      int delta = event->angleDelta().y();
      if (!delta) delta = event->angleDelta().x();
      if (delta) scaleView(qPow(2., delta / 240.)); // one wheel notch (120): factor ~1.41
      event->accept();
      return;
    }

    // Alt + wheel is passed on to the scene, i.e. to the active tool
    // (cycling tool options, if enabled in the settings).
    if (event->modifiers() & Qt::AltModifier) {
      QGraphicsView::wheelEvent(event);
      return;
    }

    // Plain scrolling (mouse wheel or two-finger touchpad scrolling) only pans the view.
    QPoint delta = event->pixelDelta();
    if (delta.isNull()) {
      const int pixelsPerNotch = QApplication::wheelScrollLines() * 20;
      delta = event->angleDelta() * pixelsPerNotch / 120;
    }
    if ((event->modifiers() & Qt::ShiftModifier) && !delta.x())
      delta = QPoint(delta.y(), 0); // Shift + wheel scrolls horizontally
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta.x());
    verticalScrollBar()->setValue(verticalScrollBar()->value() - delta.y());
    event->accept();
  }

  bool MolView::handlePinchGesture(QEvent *event) {
    if (event->type() != QEvent::NativeGesture) return false;
    auto gesture = static_cast<QNativeGestureEvent*>(event);
    if (gesture->gestureType() != Qt::ZoomNativeGesture) return false;
    scaleView(1. + gesture->value());
    event->accept();
    return true;
  }

  bool MolView::viewportEvent(QEvent *event) {
    if (handlePinchGesture(event)) return true;
    return QGraphicsView::viewportEvent(event);
  }

  bool MolView::event(QEvent *event) {
    if (handlePinchGesture(event)) return true;
    return QGraphicsView::event(event);
  }

  MolScene *MolView::scene() const {
    return dynamic_cast<MolScene*>(QGraphicsView::scene());
  }
}
