// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_COREPSBTBACKEND_H
#define RAVEN_QT_COREPSBTBACKEND_H

#include "psbtbackend.h"

#include <functional>
#include <string>

class CWallet;
class PlatformStyle;
class PsbtDialog;
class UniValue;
class WalletModel;

QT_BEGIN_NAMESPACE
class QWidget;
QT_END_NAMESPACE

/** Calls one RPC; the default runs it in this process for the wallet (CoreCall). Tests give canned results. */
typedef std::function<bool(const std::string& method, const UniValue& params, UniValue& result, QString& error)> CoreCaller;

/** Makes a caller for a wallet (null: calls without a wallet) */
CoreCaller CoreCallerFor(const CWallet* wallet);

/** The PSBT dialog's view of the node and one wallet, through decodepsbt, analyzepsbt, walletprocesspsbt and the others. */
class CorePsbtBackend : public PsbtBackend
{
public:
    explicit CorePsbtBackend(const CoreCaller& caller, bool fCanSign = true);

    bool analyse(const QString& psbt, PsbtInfo& info, QString& error) override;
    bool sign(const QString& psbt, QString& result, bool& fSigned, QString& error) override;
    bool combine(const QStringList& psbts, QString& result, QString& error) override;
    bool finalize(const QString& psbt, QString& result, QString& hex, QString& error) override;
    bool broadcast(const QString& hex, QString& txid, QString& error) override;
    bool create(const QList<PsbtRecipient>& recipients, const PsbtFunding& funding, QString& psbt, qint64& fee, QString& error) override;
    bool canSign() const override { return fCanSign; }

    /** What decodepsbt and analyzepsbt said, turned into what the dialog shows */
    static PsbtInfo infoFrom(const UniValue& decoded, const UniValue& analysed);

private:
    CoreCaller call;
    bool fCanSign;
};

/** Open the PSBT dialog for a wallet, with a PSBT or empty; it deletes itself when it is closed */
PsbtDialog* OpenPsbtDialog(const PlatformStyle* platformStyle, WalletModel* walletModel, QWidget* parent, const QString& psbt = QString());

#endif // RAVEN_QT_COREPSBTBACKEND_H
