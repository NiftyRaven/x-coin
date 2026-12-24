// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_ASSETAMOUNT_H
#define RAVEN_QT_ASSETAMOUNT_H

#include <QString>

/**
 * Amounts of assets as text, in the decimals of the asset. Integers only: the largest amounts don't fit into a double.
 */
namespace AssetAmount {

/** Decimals of the smallest amount there is, also of the coin */
static const int MAX_DECIMALS = 8;

/** Digits that the asset doesn't have are only shown if they are not zero */
QString format(qint64 amount, int decimals, bool fSeparators = false);

/** The amount of a spin box; rounded, so that 0.29 doesn't become 0.28999999 */
qint64 fromDouble(double value, int decimals);

/** False if it isn't a number, has more decimals than the asset or is too large. Spaces are ignored. */
bool parse(const QString& text, int decimals, qint64& amount);

}

#endif // RAVEN_QT_ASSETAMOUNT_H
