// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "assetamount.h"

#include <QStringList>

#include <cmath>

static const qint64 UNIT = 100000000;
static const qint64 MAX_AMOUNT = 21000000000LL * UNIT;

QString AssetAmount::format(qint64 amount, int decimals, bool fSeparators)
{
    const quint64 n = amount < 0 ? -(quint64)amount : (quint64)amount;
    QString whole = QString::number(n / UNIT);
    QString fraction = QString::number(n % UNIT).rightJustified(MAX_DECIMALS, '0');
    while (fraction.size() > decimals && fraction.endsWith('0'))
        fraction.chop(1);

    if (fSeparators) {
        // A thin space can't be mistaken for a decimal point
        for (int i = whole.size() - 3; i > 0; i -= 3)
            whole.insert(i, QChar(0x2009));
    }
    return (amount < 0 ? "-" : "") + whole + (fraction.isEmpty() ? QString() : "." + fraction);
}

qint64 AssetAmount::fromDouble(double value, int decimals)
{
    // Above 2^53 a double doesn't have every unit; the decimals of the asset are still right
    qint64 factor = UNIT;
    for (int i = 0; i < decimals; i++)
        factor /= 10;
    return std::llround(value * (UNIT / factor)) * factor;
}

bool AssetAmount::parse(const QString& text, int decimals, qint64& amount)
{
    QString number = text;
    number.remove(' ').remove(QChar(0x2009)).remove(QChar(0x00a0));

    const QStringList parts = number.split('.');
    if (decimals < 0 || decimals > MAX_DECIMALS || parts.size() > 2 || (parts[0].isEmpty() && (parts.size() < 2 || parts[1].isEmpty())))
        return false;
    for (const QString& part : parts) {
        for (const QChar& c : part) {
            if (c < '0' || c > '9')
                return false;
        }
    }

    QString fraction = parts.size() == 2 ? parts[1] : QString();
    // Zeros that don't count are not an error
    while (fraction.size() > decimals && fraction.endsWith('0'))
        fraction.chop(1);
    // Too large a number would overflow
    if (fraction.size() > decimals || parts[0].size() > 11 || parts[0].toLongLong() > MAX_AMOUNT / UNIT)
        return false;

    const qint64 n = parts[0].toLongLong() * UNIT + fraction.leftJustified(MAX_DECIMALS, '0').toLongLong();
    if (n > MAX_AMOUNT)
        return false;
    amount = n;
    return true;
}
