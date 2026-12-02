/***************************************************************************
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 ***************************************************************************/
#ifndef FILEFORMATFILTERS_H
#define FILEFORMATFILTERS_H

#include <QStringList>

/**
 * Builds the file type lists of the open/save dialogs: Molsketch's own format
 * first, then commonly used formats, then all other (OpenBabel) formats in
 * alphabetical order, instead of OpenBabel's 100+ formats in arbitrary order.
 */
namespace FileFormatFilters {
  /** Filters for opening files: "All supported files", native, common, others, "All files". */
  QStringList openFilters(const QString &nativeFilter, const QStringList &otherFilters);
  /** Filters for saving files: native, common, others. */
  QStringList saveFilters(const QString &nativeFilter, const QStringList &otherFilters);
  /** Extensions listed in a filter, e.g. "MDL MOL format (*.mol)" -> {"mol"}. */
  QStringList extensions(const QString &filter);
}

#endif // FILEFORMATFILTERS_H
