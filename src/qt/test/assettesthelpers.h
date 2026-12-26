// Copyright (c) 2026 The Raven Core developers
// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_TEST_ASSETTESTHELPERS_H
#define RAVEN_QT_TEST_ASSETTESTHELPERS_H

#include "qt/assetlistmodel.h"
#include "qt/assetpage.h"
#include "qt/darkstyle.h"
#include "qt/xtheme.h"
#include "qt/guiconstants.h"
#include "qt/platformstyle.h"

#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QGroupBox>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTest>
#include <QTimer>

#include <cmath>
#include <functional>
#include <memory>

/** What the tests of the pages that need the next asset rules share. */
namespace AssetTest {

static const qint64 UNIT = 100000000;

inline const PlatformStyle* style()
{
    static std::unique_ptr<const PlatformStyle> instance(PlatformStyle::instantiate("other"));
    return instance.get();
}

/** Access to the widgets of a page by name */
class Widgets
{
public:
    explicit Widgets(QWidget* _root) : root(_root) {}
    template <typename T> T* find(const char* name) const
    {
        T* widget = root->findChild<T*>(name);
        if (!widget)
            qFatal("no widget %s", name);
        return widget;
    }
    QPushButton* button(const char* name) const { return find<QPushButton>(name); }
    QLabel* label(const char* name) const { return find<QLabel>(name); }
    QLineEdit* line(const char* name) const { return find<QLineEdit>(name); }
    QComboBox* combo(const char* name) const { return find<QComboBox>(name); }
    QCheckBox* box(const char* name) const { return find<QCheckBox>(name); }
    AssetTableView* view(const char* name) const { return find<AssetTableView>(name); }
    /** Select a row by its id; the rest of the widgets follow */
    bool select(const char* name, const QString& id) const
    {
        AssetTableView* table = view(name);
        for (int row = 0; row < table->model()->rowCount(); row++) {
            if (table->model()->index(row, 0).data(AssetListModel::IdRole).toString() == id) {
                table->selectRow(row);
                return true;
            }
        }
        return false;
    }
    bool choose(const char* name, const QString& data) const
    {
        const int n = combo(name)->findData(data);
        combo(name)->setCurrentIndex(n);
        return n >= 0;
    }
    /** All texts of a table */
    QString texts(const char* name) const
    {
        QStringList lines;
        const QAbstractItemModel* model = view(name)->model();
        for (int row = 0; row < model->rowCount(); row++) {
            QStringList cells;
            for (int column = 0; column < model->columnCount(); column++)
                cells << model->index(row, column).data().toString();
            lines << cells.join(" | ");
        }
        return QString(lines.join("\n")).remove(QChar(0x2009));
    }

private:
    QWidget* root;
};

/** Answer the next message box, and keep its texts */
inline void answerBox(QMessageBox::StandardButton answer, QString* text = nullptr)
{
    QTimer::singleShot(0, qApp, [answer, text]() {
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            QMessageBox* box = qobject_cast<QMessageBox*>(widget);
            if (!box || !box->isVisible())
                continue;
            if (text)
                *text = QString(box->text() + "\n" + box->informativeText()).remove(QChar(0x2009));
            QAbstractButton* button = box->button(answer);
            if (!button)
                button = box->buttons().first();
            button->setEnabled(true);
            button->click();
            return;
        }
        qWarning("no message box");
    });
}

/** Everything that can be reached with the keyboard has a name for screen readers, and shortcuts don't clash on a tab */
inline QString accessibilityProblem(QWidget* page)
{
    for (QWidget* widget : page->findChildren<QWidget*>()) {
        if (!(widget->focusPolicy() & Qt::TabFocus) || !widget->isVisibleTo(page) || widget->objectName().startsWith("qt_"))
            continue;
        if (qobject_cast<QAbstractButton*>(widget) || qobject_cast<QTabBar*>(widget) || qobject_cast<QTabWidget*>(widget) || qobject_cast<QGroupBox*>(widget) || qobject_cast<QLabel*>(widget) || qobject_cast<QScrollArea*>(widget))
            continue;
        if (QLineEdit* edit = qobject_cast<QLineEdit*>(widget)) {
            if (qobject_cast<QComboBox*>(edit->parentWidget()) || qobject_cast<QAbstractSpinBox*>(edit->parentWidget()))
                continue;
        }
        if (widget->accessibleName().isEmpty()) {
            bool fBuddy = false;
            for (QLabel* label : page->findChildren<QLabel*>())
                fBuddy = fBuddy || label->buddy() == widget;
            if (!fBuddy)
                return widget->metaObject()->className() + QString(" ") + widget->objectName();
        }
    }
    return QString();
}

/** Shortcuts of the visible widgets that are used twice, at the moment */
inline QString shortcutProblem(QWidget* page)
{
    QMap<QChar, QString> used;
    // The menu bar of the window is always there
    for (const QChar& key : QString("fwh"))
        used[key] = "menu bar";
    auto add = [&used](const QString& text) -> QString {
        const int n = text.indexOf('&');
        if (n < 0 || n + 1 >= text.size() || text[n + 1] == '&')
            return QString();
        const QChar key = text[n + 1].toLower();
        if (used.contains(key))
            return used[key] + " / " + text;
        used[key] = text;
        return QString();
    };
    for (QTabWidget* tabs : page->findChildren<QTabWidget*>()) {
        for (int i = 0; tabs->isVisibleTo(page) && i < tabs->count(); i++) {
            const QString problem = add(tabs->tabText(i));
            if (!problem.isEmpty())
                return problem;
        }
    }
    for (QWidget* widget : page->findChildren<QWidget*>()) {
        if (!widget->isVisibleTo(page))
            continue;
        QString text;
        if (QAbstractButton* button = qobject_cast<QAbstractButton*>(widget))
            text = button->text();
        else if (QLabel* label = qobject_cast<QLabel*>(widget))
            text = label->buddy() ? label->text() : QString();
        else if (QGroupBox* group = qobject_cast<QGroupBox*>(widget))
            text = group->title();
        const QString problem = add(text);
        if (!problem.isEmpty())
            return problem;
    }
    return QString();
}

/** The contrast of WCAG 2, 1 to 21 */
inline double contrast(const QColor& a, const QColor& b)
{
    auto luminance = [](const QColor& color) {
        auto part = [](double c) { return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); };
        return 0.2126 * part(color.redF()) + 0.7152 * part(color.greenF()) + 0.0722 * part(color.blueF());
    };
    const double la = luminance(a), lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

/** Text that is shown and enabled has a contrast of at least 4.5 to what is behind it, measured in the picture */
inline QString contrastProblem(QWidget* page)
{
    QApplication::processEvents();
    const QImage image = page->grab().toImage();
    const QRect all = image.rect();
    for (QWidget* widget : page->findChildren<QWidget*>()) {
        QString text;
        if (QLabel* label = qobject_cast<QLabel*>(widget))
            text = label->text();
        else if (QAbstractButton* button = qobject_cast<QAbstractButton*>(widget))
            text = button->text();
        else if (QGroupBox* group = qobject_cast<QGroupBox*>(widget))
            text = group->title();
        if (text.isEmpty() || !widget->isVisible() || !widget->isEnabled() || widget->visibleRegion().isEmpty())
            continue;
        QRect rect(widget->mapTo(page, QPoint(0, 0)), widget->size());
        if (QGroupBox* group = qobject_cast<QGroupBox*>(widget))
            rect.setHeight(group->fontMetrics().height());
        rect &= all & QRect(widget->mapTo(page, widget->visibleRegion().boundingRect().topLeft()), widget->visibleRegion().boundingRect().size());
        QMap<QRgb, int> counts;
        for (int y = rect.top(); y <= rect.bottom(); y++) {
            for (int x = rect.left(); x <= rect.right(); x++)
                counts[image.pixel(x, y)]++;
        }
        QRgb background = 0;
        for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
            if (!counts.contains(background) || it.value() > counts[background])
                background = it.key();
        }
        double best = 1;
        for (auto it = counts.constBegin(); it != counts.constEnd(); ++it)
            best = std::max(best, contrast(QColor(it.key()), QColor(background)));
        if (best < 4.5)
            return QString("%1 (%2): %3").arg(widget->objectName(), text.left(40)).arg(best, 0, 'f', 2);
    }
    return QString();
}

/** X Coin's look: its dark ("default") or its light theme, drawn by DarkStyle as the wallet does. DarkStyle is set
 *  once: it shares one Fusion base between its instances, which the first one to go would delete. */
inline void setMode(bool fDark)
{
    XThemeUse(fDark ? QStringLiteral("default") : QStringLiteral("light"));
    if (!qobject_cast<DarkStyle*>(QApplication::style()))
        QApplication::setStyle(new DarkStyle);
    QPalette palette = QApplication::style()->standardPalette();
    XThemePolish(palette);
    QApplication::setPalette(palette);
    qApp->setStyleSheet(XAppStyleSheet());
}

/** In the light and in the dark mode */
inline void inBothModes(const std::function<void()>& test)
{
    for (bool fDark : {false, true}) {
        setMode(fDark);
        test();
    }
    qApp->setStyleSheet(QString());
    setMode(false);
}

/** Run the shots in both modes, with normal and large fonts. The prefix ends with the name of the page. */
inline void screenshots(const QString& page, const std::function<void(const QString& prefix)>& shots)
{
    const QString dir = QString::fromLocal8Bit(qgetenv("ASSET_SCREENSHOTS"));
    QVERIFY(QDir().mkpath(dir));
    const QFont font = QApplication::font();
    for (bool fDark : {false, true}) {
        setMode(fDark);
        for (bool fLarge : {false, true}) {
            QFont testFont("Open Sans");
            testFont.setPointSizeF(fLarge ? 16 : 10);
            QApplication::setFont(testFont);
            shots(QString("%1/%2-%3-%4-").arg(dir, fDark ? "dark" : "light", fLarge ? "large" : "normal", page));
        }
    }
    qApp->setStyleSheet(QString());
    setMode(false);
    QApplication::setFont(font);
}

inline void shot(QWidget* widget, const QString& file)
{
    QTest::qWait(50);
    QVERIFY(widget->grab().save(file + ".png"));
}

/** The box with this name when it opens; it is closed then */
inline void shotBox(const QString& object, const QString& file)
{
    QTimer::singleShot(50, qApp, [object, file]() {
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            if (widget->objectName() == object) {
                widget->grab().save(file + ".png");
                widget->close();
            }
        }
    });
}

} // namespace AssetTest

#endif // RAVEN_QT_TEST_ASSETTESTHELPERS_H
