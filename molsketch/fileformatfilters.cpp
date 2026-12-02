/***************************************************************************
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 ***************************************************************************/
#include "fileformatfilters.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <algorithm>

namespace FileFormatFilters {
  // Commonly used formats, in the order they are listed
  static const QStringList COMMON_EXTENSIONS{"mol", "sdf", "smi", "inchi", "cml", "cdx", "cdxml", "pdb", "xyz", "mol2"};

  QStringList extensions(const QString &filter) {
    QStringList result;
    static const QRegularExpression pattern("\\*\\.([^\\s)]+)");
    auto matches = pattern.globalMatch(filter);
    while (matches.hasNext()) result << matches.next().captured(1);
    return result;
  }

  static int commonRank(const QString &filter) {
    int best = -1;
    for (const auto &extension : extensions(filter)) {
      int rank = COMMON_EXTENSIONS.indexOf(extension.toLower());
      if (rank >= 0 && (best < 0 || rank < best)) best = rank;
    }
    return best;
  }

  /** Native filter, then the common formats, then all others alphabetically (duplicates removed). */
  static QStringList orderedFilters(const QString &nativeFilter, const QStringList &otherFilters) {
    QStringList others = otherFilters;
    others.removeDuplicates();
    others.removeAll(nativeFilter);
    std::stable_sort(others.begin(), others.end(), [](const QString &a, const QString &b) {
      const int rankA = commonRank(a), rankB = commonRank(b);
      if (rankA >= 0 || rankB >= 0) {
        if (rankA < 0) return false;
        if (rankB < 0) return true;
        if (rankA != rankB) return rankA < rankB;
      }
      return a.compare(b, Qt::CaseInsensitive) < 0;
    });
    return QStringList{nativeFilter} + others;
  }

  QStringList openFilters(const QString &nativeFilter, const QStringList &otherFilters) {
    QStringList ordered = orderedFilters(nativeFilter, otherFilters);
    QStringList allExtensions;
    for (const auto &filter : ordered)
      for (const auto &extension : extensions(filter))
        allExtensions << "*." + extension;
    allExtensions.removeDuplicates();
    return QStringList{QCoreApplication::translate("FileFormatFilters", "All supported files (%1)").arg(allExtensions.join(' '))}
        + ordered
        + QStringList{QCoreApplication::translate("FileFormatFilters", "All files (*)")};
  }

  QStringList saveFilters(const QString &nativeFilter, const QStringList &otherFilters) {
    return orderedFilters(nativeFilter, otherFilters);
  }
}
