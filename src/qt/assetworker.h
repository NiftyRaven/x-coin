// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_ASSETWORKER_H
#define RAVEN_QT_ASSETWORKER_H

#include <QMutex>
#include <QObject>

#include <functional>
#include <thread>

/** Runs one piece of work at a time on another thread, and what is to be done with its result on this one. */
class AssetWorker : public QObject
{
    Q_OBJECT

public:
    typedef std::function<void()> Result;

    explicit AssetWorker(QObject* parent);
    /** Waits for the work; its result is dropped */
    ~AssetWorker();

    /** False if there is work already. The work runs on the other thread and returns what to do afterwards on this one. */
    bool start(const std::function<Result()>& work);
    bool isWorking() const { return fWorking; }

private Q_SLOTS:
    void done();

private:
    std::thread thread;
    bool fWorking;
    QMutex mutex;
    Result result;
};

#endif // RAVEN_QT_ASSETWORKER_H
