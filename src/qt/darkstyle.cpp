/*
###############################################################################
#                                                                             #
# The MIT License                                                             #
#                                                                             #
# Copyright (C) 2017 by Juergen Skrotzky (JorgenVikingGod@gmail.com)          #
#               >> https://github.com/Jorgen-VikingGod                        #
#                                                                             #
# Sources: https://github.com/Jorgen-VikingGod/Qt-Frameless-Window-DarkStyle  #
# X Coin 1.1 restyle: black / white / sharp.                                  #
#                                                                             #
###############################################################################
*/

#include <QDebug>
#include "darkstyle.h"
#include "xtheme.h"

DarkStyle::DarkStyle():
  DarkStyle(styleBase())
{ }

DarkStyle::DarkStyle(QStyle *style):
  QProxyStyle(style)
{ }

QStyle *DarkStyle::styleBase(QStyle *style) const {
  static QStyle *base = !style ? QStyleFactory::create(QStringLiteral("Fusion")) : style;
  return base;
}

QStyle *DarkStyle::baseStyle() const
{
  return styleBase();
}

void DarkStyle::polish(QPalette &palette)
{
  XThemePolish(palette);
}

void DarkStyle::polish(QApplication *app)
{
  if (!app) return;

  QFont defaultFont = QApplication::font();
  defaultFont.setFamily(QStringLiteral("Open Sans"));
  defaultFont.setLetterSpacing(QFont::AbsoluteSpacing, -0.2);
  app->setFont(defaultFont);

  const QString qsStylesheet = XAppStyleSheet();
  if (!qsStylesheet.isEmpty())
    app->setStyleSheet(qsStylesheet);
}
