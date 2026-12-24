// Copyright (c) 2026 The Raven Core developers
// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "assetwidgets.h"

#include "assetlistmodel.h"
#include "guiconstants.h"
#include "guiutil.h"
#include "xtheme.h"

#include <QComboBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

namespace AssetWidgets {

QPushButton* button(const QString& name, const QString& text, const QString& tip, QWidget* parent)
{
    QPushButton* button = new QPushButton(text, parent);
    button->setObjectName(name);
    button->setToolTip(tip);
    button->setAccessibleDescription(tip);
    button->setAutoDefault(false);
    return button;
}

QLabel* text(const QString& name, QWidget* parent)
{
    QLabel* label = new QLabel(parent);
    label->setObjectName(name);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    return label;
}

QLabel* warning(const QString& name, QWidget* parent)
{
    QLabel* label = text(name, parent);
    label->setAccessibleName(QObject::tr("Warning"));
    // The theme colour for bad news, checked for contrast on every X Coin theme
    label->setStyleSheet(QStringLiteral("color: ") + XThemeCss("negative"));
    label->hide();
    return label;
}

void setWarning(QLabel* label, const QString& text)
{
    label->setText(text);
    label->setAccessibleDescription(text);
    label->setVisible(!text.isEmpty());
}

QLineEdit* line(const QString& name, const QString& placeholder, QWidget* parent, bool fFixedPitch)
{
    QLineEdit* edit = new QLineEdit(parent);
    edit->setObjectName(name);
    edit->setPlaceholderText(placeholder);
    if (fFixedPitch)
        edit->setFont(GUIUtil::fixedPitchFont());
    return edit;
}

AssetTableView* table(const QString& name, const QString& title, AssetListProxy* proxy, QWidget* parent)
{
    AssetTableView* view = new AssetTableView(parent);
    view->setObjectName(name);
    view->setAccessibleName(title);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->setModel(proxy);
    view->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    return view;
}

void addRow(QFormLayout* form, const QString& label, QWidget* field)
{
    QLabel* title = new QLabel(label, field->parentWidget());
    title->setBuddy(field->focusProxy() ? field->focusProxy() : field); // it has to take the focus itself
    form->addRow(title, field);
}

void setItems(QComboBox* box, const QList<QPair<QString, QString> >& items)
{
    const QVariant chosen = box->currentData();
    const QString text = box->currentText();
    const bool fBlocked = box->blockSignals(true);
    box->clear();
    for (const QPair<QString, QString>& item : items)
        box->addItem(item.first, item.second.isEmpty() ? item.first : item.second);
    int n = box->findData(chosen);
    if (n < 0 && !box->isEditable() && box->count() > 0)
        n = 0;
    box->setCurrentIndex(n);
    if (box->isEditable())
        box->setEditText(text);
    box->blockSignals(fBlocked);
}

int selectedRow(const AssetTableView* view)
{
    const QModelIndexList rows = view->selectionModel()->selectedRows();
    const QAbstractProxyModel* proxy = qobject_cast<const QAbstractProxyModel*>(view->model());
    return rows.isEmpty() ? -1 : proxy ? proxy->mapToSource(rows.first()).row() : rows.first().row();
}

QString question(const QString& title, const QList<QPair<QString, QString> >& rows, const QStringList& notes)
{
    QString text = GUIUtil::HtmlEscape(title) + "<hr /><table>";
    for (const QPair<QString, QString>& row : rows)
        text += QString("<tr><td>%1&nbsp;</td><td><b>%2</b></td></tr>").arg(GUIUtil::HtmlEscape(row.first), GUIUtil::HtmlEscape(row.second, true));
    text += "</table><hr />";
    QStringList escaped;
    for (const QString& note : notes)
        escaped << GUIUtil::HtmlEscape(note, true);
    return text + escaped.join("<br /><br />");
}

} // namespace AssetWidgets
