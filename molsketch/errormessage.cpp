/***************************************************************************
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 ***************************************************************************/
#include "errormessage.h"

#include <QApplication>
#include <QDebug>
#include <QMessageBox>

namespace ErrorMessage {
  void show(QWidget *parent, const QString &whatHappened, const QString &whatToDo, const QString &details) {
    qWarning().noquote() << whatHappened << whatToDo << details;
    if (!parent) parent = QApplication::activeWindow(); // keep the dialog in front of the main window
    QMessageBox box(QMessageBox::Warning, QApplication::applicationName(), whatHappened, QMessageBox::Ok, parent);
    box.setInformativeText(whatToDo);
    if (!details.isEmpty()) box.setDetailedText(details);
    box.exec();
  }
}
