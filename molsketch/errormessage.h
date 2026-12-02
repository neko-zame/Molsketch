/***************************************************************************
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 ***************************************************************************/
#ifndef ERRORMESSAGE_H
#define ERRORMESSAGE_H

#include <QString>

class QWidget;

/**
 * Shows an error in a consistent, user-oriented way:
 * what happened (with the likely cause), what the user can do about it,
 * and technical details hidden behind "Show Details...".
 */
namespace ErrorMessage {
  void show(QWidget *parent, const QString &whatHappened, const QString &whatToDo, const QString &details = QString());
}

#endif // ERRORMESSAGE_H
