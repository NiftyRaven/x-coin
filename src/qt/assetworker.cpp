// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "assetworker.h"

#include "util.h"

#include <QMutexLocker>

AssetWorker::AssetWorker(QObject* parent) :
    QObject(parent),
    fWorking(false)
{
}

AssetWorker::~AssetWorker()
{
    if (thread.joinable())
        thread.join();
}

bool AssetWorker::start(const std::function<Result()>& work)
{
    if (fWorking)
        return false;
    if (thread.joinable())
        thread.join();

    fWorking = true;
    thread = std::thread([this, work]() {
        RenameThread("raven-assetwork");
        Result next;
        try {
            next = work();
        } catch (const std::exception& e) {
            PrintExceptionContinue(&e, "AssetWorker");
        }
        {
            QMutexLocker lock(&mutex);
            result = next;
        }
        QMetaObject::invokeMethod(this, "done", Qt::QueuedConnection);
    });
    return true;
}

void AssetWorker::done()
{
    Result next;
    {
        QMutexLocker lock(&mutex);
        next.swap(result);
    }
    fWorking = false;
    if (next)
        next();
}
