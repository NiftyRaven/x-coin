// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_ASSETWIDGETS_H
#define RAVEN_QT_ASSETWIDGETS_H

#include "assetpage.h"

#include <QList>
#include <QPair>
#include <QString>

class AssetListProxy;

QT_BEGIN_NAMESPACE
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
QT_END_NAMESPACE

/** The widgets that the pages of the asset area are made of. */
namespace AssetWidgets {

QPushButton* button(const QString& name, const QString& text, const QString& tip, QWidget* parent);

/** Text that can be selected and wraps */
QLabel* text(const QString& name, QWidget* parent);

/** Text about a danger, in the colour of warnings; hidden while it is empty. Its role is told to screen readers. */
QLabel* warning(const QString& name, QWidget* parent);
void setWarning(QLabel* label, const QString& text);

QLineEdit* line(const QString& name, const QString& placeholder, QWidget* parent, bool fFixedPitch = true);

AssetTableView* table(const QString& name, const QString& title, AssetListProxy* proxy, QWidget* parent);

/** A row of a form, with a label that leads to its field */
void addRow(QFormLayout* form, const QString& label, QWidget* field);

/** Fill a box and keep what was chosen; the data is the text if there is none */
void setItems(QComboBox* box, const QList<QPair<QString, QString> >& items);

/** Row of the selection, in the model below the proxy; -1 if there is none */
int selectedRow(const AssetTableView* view);

/** A question as HTML: what is to be done, a table of what that means, and what can't be undone */
QString question(const QString& title, const QList<QPair<QString, QString> >& rows, const QStringList& notes);

}

#endif // RAVEN_QT_ASSETWIDGETS_H
