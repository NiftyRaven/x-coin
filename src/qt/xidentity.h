// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_XIDENTITY_H
#define RAVEN_QT_XIDENTITY_H

#include <QString>

class WalletModel;

/** @handle whose root asset this wallet holds. Empty when nothing is claimed. */
QString ClaimedHandle(WalletModel* model);

#endif
