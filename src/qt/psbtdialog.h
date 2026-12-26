// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_PSBTDIALOG_H
#define RAVEN_QT_PSBTDIALOG_H

#include "psbtbackend.h"

#include <QDialog>

#include <functional>
#include <memory>

class AssetWorker;
class PlatformStyle;

QT_BEGIN_NAMESPACE
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
QT_END_NAMESPACE

/**
 * A partially signed transaction: load it from a file or the clipboard, see every input and output with its assets, sign it
 * with this wallet, combine it with the copies of other signers, finalize it, send it or save it for the next signer.
 * Electrum's "Load transaction" with PSBT, on both chains; the same steps as decodepsbt, analyzepsbt, walletprocesspsbt,
 * combinepsbt, finalizepsbt and sendrawtransaction in the console.
 */
class PsbtDialog : public QDialog
{
    Q_OBJECT

public:
    PsbtDialog(const PlatformStyle* platformStyle, QWidget* parent = nullptr);
    ~PsbtDialog();

    /** The backend stays with the caller */
    void setBackend(PsbtBackend* backend);
    /** How an amount of coins is written (unit of the user) */
    void setCoinFormatter(const std::function<QString(qint64)>& formatter);
    /** Called before signing; returns what keeps the wallet unlocked, null if the user cancelled */
    void setUnlocker(const std::function<std::shared_ptr<void>()>& unlocker);

    /** Show this PSBT (base64) and what it does */
    void setPsbt(const QString& psbt);
    QString psbt() const;
    /** The complete transaction, once finalized */
    QString transactionHex() const { return strHex; }
    const PsbtInfo& info() const { return currentInfo; }
    bool isWorking() const;
    QString statusText() const;

    /** Base64 from what a file has: the binary format of BIP174 or its base64 text */
    static QString fromFileData(const QByteArray& data);
    /** The binary format of BIP174 for a file */
    static QByteArray toFileData(const QString& psbt);
    /** An amount of an asset, without trailing zeros */
    static QString formatAsset(qint64 amount);

public Q_SLOTS:
    void loadFile();
    void paste();
    void combineFile();
    void combineClipboard();
    void sign();
    void finalize();
    void broadcast();
    void saveFile();
    void copy();
    void copyHex();

Q_SIGNALS:
    /** A transaction was sent */
    void sent(const QString& txid);

private Q_SLOTS:
    void textEdited();

private:
    void analyse();
    void combineWith(const QString& other);
    void showInfo();
    void showResult(const QString& text, bool fError);
    void updateButtons();
    QString formatCoins(qint64 amount) const;

    PsbtBackend* backend = nullptr;
    AssetWorker* worker;
    std::function<QString(qint64)> coinFormatter;
    std::function<std::shared_ptr<void>()> unlocker;

    PsbtInfo currentInfo;
    bool fValid = false;
    QString strHex;
    bool fIgnoreEdit = false;

    QPlainTextEdit* psbtText;
    QLabel* status;
    QTableWidget* inputs;
    QTableWidget* outputs;
    QLabel* summary;
    QLabel* warnings;
    QLabel* result;
    QPushButton* buttonLoad;
    QPushButton* buttonPaste;
    QPushButton* buttonCombine;
    QPushButton* buttonSign;
    QPushButton* buttonFinalize;
    QPushButton* buttonBroadcast;
    QPushButton* buttonSave;
    QPushButton* buttonCopy;
    QPushButton* buttonCopyHex;
};

#endif // RAVEN_QT_PSBTDIALOG_H
