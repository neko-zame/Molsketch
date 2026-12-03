/***************************************************************************
 *   Copyright (C) 2007-2008 by Harm van Eersel                            *
 *   Copyright (C) 2009 Tim Vandermeersch                                  *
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

#include <QtGui>
#include <QtSvg>

#include "fileio.h"
#include "scenesettings.h"
#include "atom.h"
#include "bond.h"
#include "molecule.h"
#include "element.h"
#include "molscene.h"
#include "commands.h"

namespace Molsketch
{

  bool saveToSVG( const QString & fileName, MolScene * scene )
  {
    // Trying to open a file with filename
    QFile file(fileName);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) return false;

    file.write(scene->toSvg());
    file.close();

    return true;
  }

  bool writeMskFile(const QString &fileName, abstractXmlObject *xmlObject) // TODO compare output to old version // TODO turn into static member function
  {
    QFile file(fileName);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
      qCritical() << "Could not open file to write: " + fileName;
      return false;
    }

    QXmlStreamWriter xml(&file);
    xml.setAutoFormatting(true);
    xml.writeStartDocument();
    xml << *xmlObject ;
    xml.writeEndDocument();
    qDebug() << "File written: " + fileName;
    return true;
  }

  QString readMskFile(const QString &fileName, MolScene *scene) // TODO this should be a static member of MolScene and create the scene from the file
  {
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
      return file.errorString();

    QXmlStreamReader xml(&file);
    while (xml.name().toString() != scene->xmlName()
           && xml.name().toString() != "div"
           && xml.name().toString() != Molecule::xmlClassName() // TODO extract
           && !xml.atEnd()) // TODO div is only for old versions
      xml.readNext() ;
    if (xml.atEnd() && !xml.hasError())
      return QObject::tr("The file does not contain a Molsketch drawing.");
    if (!xml.atEnd()) {
      if (xml.name().toString() == scene->xmlName() || xml.name().toString() == "div") {
        scene->settings()->beginReadingDocument();
        xml >> *scene ;
        scene->settings()->finishReadingDocument();
      }
      if (xml.name().toString() == Molecule::xmlClassName()) {
        auto molecule = new Molecule;
        xml >> *molecule;
        Commands::ItemAction::addItemToScene(molecule, scene, QObject::tr("Open molecule"));
      }
    }
    if (xml.hasError()) {
      qDebug() << "ERROR while reading " << fileName;
      qDebug() << xml.errorString();
      return QObject::tr("%1 (line %2, column %3)").arg(xml.errorString()).arg(xml.lineNumber()).arg(xml.columnNumber());
    }
    return QString();
  }

  bool exportFile(const QString &fileName, MolScene * scene, const qreal &scaling) // TODO make part of scene
  {
    // Clear selection
    QList<QGraphicsItem*> selList(scene->selectedItems());
    scene->clearSelection();

    QImage image = scene->renderImage(scene->itemsBoundingRect(), scaling);

    // Restore selection
    foreach(QGraphicsItem* item, selList) item->setSelected(true);

    return image.save(fileName);
  }


  bool printFile(QPrinter &printer, MolScene * scene)
  {
    // Creating the painter
    QPainter painter(&printer);

    // Clear selection
    QList<QGraphicsItem*> selList(scene->selectedItems());
    scene->clearSelection();

    // Print what the page frame shows, at real size (a default-length bond is 5.08 mm, ACS style).
    // If the drawing does not fit on the page, it is moved onto the page, and scaled down if needed.
    const QRectF page = scene->pageRect();
    const QRectF printable = scene->printableRect();
    const QRectF content = scene->contentRect();
    QRectF source = page;
    if (!content.isEmpty() && !printable.contains(content)) {
      if (content.width() <= printable.width() && content.height() <= printable.height()) {
        source.translate(content.center() - printable.center()); // fits: just center it on the page
      } else {
        const qreal factor = qMax(content.width() / printable.width(), content.height() / printable.height());
        source = QRectF(QPointF(), page.size() * factor);
        source.moveCenter(content.center() + (page.center() - printable.center()) * factor);
      }
    }
    // The whole sheet of paper, in the painter's coordinates (whose origin is the printable area unless "full page")
    QRectF target = printer.paperRect(QPrinter::DevicePixel);
    if (!printer.fullPage()) target.translate(-printer.pageRect(QPrinter::DevicePixel).topLeft());
    scene->render(&painter, target, source, Qt::KeepAspectRatio);

    // Restore selection
    foreach(QGraphicsItem* item, selList) item->setSelected(true);

    return true;
  }

  QList<Molecule *> moleculesFromFile(const QString &fileName)
  {
    QList<Molecule*> result;

    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
      return result;

    QXmlStreamReader xml(&file);
    while (xml.readNextStartElement())
    {
      if(xml.name() != Molecule::xmlClassName()) continue;
      Molecule *m = new Molecule;
      m->readXml(xml);
      result << m;
    }

    if (xml.hasError()) {
      qDebug() << "ERROR while reading " << fileName;
      qDebug() << xml.errorString();
    }

    return result;
  }

}
