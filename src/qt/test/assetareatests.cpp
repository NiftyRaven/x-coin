// Copyright (c) 2026 The X Coin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "assetareatests.h"

#include "qt/assetamount.h"
#include "qt/assetlistmodel.h"
#include "qt/assetwidgets.h"
#include "qt/xtheme.h"

#include <QLabel>
#include <QRegularExpression>
#include <QWidget>

#include <cmath>

namespace {

const qint64 UNIT = 100000000;

double Channel(int c)
{
    const double s = c / 255.0;
    return s <= 0.03928 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
}

double Contrast(const QColor& a, const QColor& b)
{
    const double l1 = 0.2126 * Channel(a.red()) + 0.7152 * Channel(a.green()) + 0.0722 * Channel(a.blue());
    const double l2 = 0.2126 * Channel(b.red()) + 0.7152 * Channel(b.green()) + 0.0722 * Channel(b.blue());
    return (std::max(l1, l2) + 0.05) / (std::min(l1, l2) + 0.05);
}

AssetListRow Row(const QString& id, const QString& name, qint64 amount)
{
    AssetListRow row;
    row.id = id;
    row.texts << name << AssetAmount::format(amount, 2);
    row.keys << QVariant() << QVariant(amount);
    return row;
}

} // namespace

void AssetAreaTests::amountTest()
{
    QCOMPARE(AssetAmount::format(0, 0), QString("0"));
    QCOMPARE(AssetAmount::format(5 * UNIT, 3), QString("5.000"));
    QCOMPARE(AssetAmount::format(UNIT + 1, 0), QString("1.00000001")); // digits that are not zero are shown
    QCOMPARE(AssetAmount::format(-25 * UNIT / 10, 2), QString("-2.50"));
    // The largest amount of X Coin's assets doesn't fit into a double
    QCOMPARE(AssetAmount::format(21000000000LL * UNIT, 8), QString("21000000000.00000000"));
    QCOMPARE(AssetAmount::fromDouble(0.29, 2), 29 * UNIT / 100);

    qint64 amount = 0;
    QVERIFY(AssetAmount::parse("1 000.25", 2, amount));
    QCOMPARE(amount, 100025 * UNIT / 100);
    QVERIFY(AssetAmount::parse("7", 0, amount));
    QCOMPARE(amount, 7 * UNIT);
    QVERIFY(!AssetAmount::parse("1.5", 0, amount));   // the asset has no decimals
    QVERIFY(!AssetAmount::parse("0.001", 2, amount)); // more decimals than the asset
    QVERIFY(!AssetAmount::parse("abc", 8, amount));
    QVERIFY(!AssetAmount::parse("", 8, amount));
    QVERIFY(!AssetAmount::parse("99999999999999999999", 8, amount)); // too large
}

void AssetAreaTests::listTest()
{
    AssetListModel model({"Name", "Amount"}, {1}, nullptr);
    AssetListProxy proxy(nullptr);
    proxy.setSourceModel(&model);
    model.setRows({Row("ALPHA", "ALPHA", 5 * UNIT), Row("ALPHA/GOLD", "ALPHA/GOLD", 120 * UNIT), Row("BETA", "BETA", 30 * UNIT)});
    QCOMPARE(model.rowCount(), 3);
    QCOMPARE(model.columnCount(), 2);
    QCOMPARE(model.headerData(1, Qt::Horizontal).toString(), QString("Amount"));
    QCOMPARE(model.rowOf("BETA"), 2);
    QCOMPARE(model.rowOf("NOSUCH"), -1);
    QVERIFY(model.data(model.index(0, 1), Qt::TextAlignmentRole).toInt() & Qt::AlignRight);
    QVERIFY(!(model.data(model.index(0, 0), Qt::TextAlignmentRole).toInt() & Qt::AlignRight));

    // Amounts sort as numbers, not as text: 5 < 30 < 120
    proxy.sort(1, Qt::AscendingOrder);
    QCOMPARE(proxy.data(proxy.index(0, 0)).toString(), QString("ALPHA"));
    QCOMPARE(proxy.data(proxy.index(1, 0)).toString(), QString("BETA"));
    QCOMPARE(proxy.data(proxy.index(2, 0)).toString(), QString("ALPHA/GOLD"));

    // The filter finds a text in any column, without regard to case
    proxy.setText("gold");
    QVERIFY(proxy.isFiltered());
    QCOMPARE(proxy.rowCount(), 1);
    proxy.setText("30");
    QCOMPARE(proxy.rowCount(), 1);
    proxy.setText("");
    QCOMPARE(proxy.rowCount(), 3);

    // New rows about the same assets keep the ids
    model.setRows({Row("BETA", "BETA", 31 * UNIT)});
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.row(0).texts.at(1), QString("31.00"));
}

void AssetAreaTests::warningTest()
{
    const QString previous = XThemeId();
    QWidget parent;
    // A warning is readable on the pages of every X Coin theme
    for (int i = 0; i < XThemeCount(); ++i) {
        XThemeUse(XThemeIdAt(i));
        QLabel* label = AssetWidgets::warning("warning", &parent);
        QVERIFY(label->isHidden());
        const QRegularExpressionMatch match = QRegularExpression("color: *(#[0-9A-Fa-f]{6})").match(label->styleSheet());
        QVERIFY2(match.hasMatch(), qPrintable(label->styleSheet()));
        const QColor color(match.captured(1));
        for (const char* back : {"bg", "panel", "page"}) {
            const double contrast = Contrast(color, XThemeColor(back));
            QVERIFY2(contrast >= 4.5, qPrintable(QString("%1: %2 on %3 (%4) contrast %5").arg(XThemeIdAt(i), color.name(), back, XThemeColor(back).name()).arg(contrast)));
        }
        AssetWidgets::setWarning(label, "careful");
        QVERIFY(!label->isHidden());
        QCOMPARE(label->text(), QString("careful"));
        AssetWidgets::setWarning(label, QString());
        QVERIFY(label->isHidden());
        delete label;
    }
    XThemeUse(previous);
}
