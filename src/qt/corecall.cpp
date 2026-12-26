// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "corecall.h"

#include "optionsmodel.h"
#include "ravenunits.h"
#include "walletmodel.h"

#include "rpc/server.h"
#include "wallet/wallet.h"

#include <QUrl>

QString CoreErrorText(const UniValue& error)
{
    const UniValue& message = error.isObject() ? find_value(error, "message") : NullUniValue;
    return QString::fromStdString(message.isStr() ? message.get_str() : error.write());
}

bool CoreCall(const CWallet* wallet, const std::string& method, const UniValue& params, UniValue& result, QString& error)
{
    JSONRPCRequest request;
    request.strMethod = method;
    request.params = params;
    if (wallet) {
        const QByteArray name = QUrl::toPercentEncoding(QString::fromStdString(wallet->GetName()));
        request.URI = "/wallet/" + std::string(name.constData(), name.length());
    }
    try {
        result = tableRPC.execute(request);
        return true;
    } catch (const UniValue& e) {
        error = CoreErrorText(e);
    } catch (const std::exception& e) {
        error = QString::fromStdString(e.what());
    }
    return false;
}

std::shared_ptr<void> UnlockWalletModel(WalletModel* walletModel)
{
    if (!walletModel)
        return nullptr;

    std::shared_ptr<WalletModel::UnlockContext> context = std::make_shared<WalletModel::UnlockContext>(walletModel->requestUnlock());
    if (!context->isValid())
        return nullptr;
    return context;
}

QString FormatCoins(const WalletModel* walletModel, qint64 amount)
{
    const int nUnit = walletModel && const_cast<WalletModel*>(walletModel)->getOptionsModel() ? const_cast<WalletModel*>(walletModel)->getOptionsModel()->getDisplayUnit() : (int)RavenUnits::RVN;
    return RavenUnits::formatWithUnit(nUnit, amount, false, RavenUnits::separatorAlways);
}
