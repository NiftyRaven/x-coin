// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_COREJSON_H
#define RAVEN_QT_COREJSON_H

#include "amount.h"
#include "tinyformat.h"
#include "utilstrencodings.h"

#include <QString>
#include <QStringList>

#include <cstdlib>

#include <univalue.h>

/** Small readers of RPC results, for the backends that call the RPC interface. They never throw. */
namespace CoreJson {

inline QString str(const UniValue& object, const char* key)
{
    const UniValue& value = find_value(object, key);
    if (value.isStr())
        return QString::fromStdString(value.get_str());
    if (value.isNum())
        return QString::fromStdString(value.getValStr());
    return QString();
}

inline bool flag(const UniValue& object, const char* key, bool fDefault = false)
{
    const UniValue& value = find_value(object, key);
    return value.isBool() ? value.get_bool() : fDefault;
}

inline int integer(const UniValue& object, const char* key, int nDefault = 0)
{
    const UniValue& value = find_value(object, key);
    return value.isNum() ? value.get_int() : nDefault;
}

inline qint64 integer64(const UniValue& object, const char* key, qint64 nDefault = 0)
{
    const UniValue& value = find_value(object, key);
    return value.isNum() ? value.get_int64() : nDefault;
}

/** An amount of 8 decimals as the RPCs write it; nDefault if it isn't one */
inline qint64 amount(const UniValue& value, qint64 nDefault = 0)
{
    if (!value.isNum() && !value.isStr())
        return nDefault;
    CAmount result;
    if (!ParseFixedPoint(value.getValStr(), 8, &result))
        return nDefault;
    return result;
}

inline qint64 amount(const UniValue& object, const char* key, qint64 nDefault = 0)
{
    return amount(find_value(object, key), nDefault);
}

/** A number as the RPCs write it, with the amount's 8 decimals */
inline UniValue value(qint64 amount)
{
    UniValue result;
    result.setNumStr(strprintf("%s%d.%08d", amount < 0 ? "-" : "", std::abs(amount) / COIN, std::abs(amount) % COIN));
    return result;
}

inline QStringList strings(const UniValue& array)
{
    QStringList result;
    if (!array.isArray())
        return result;
    for (unsigned int i = 0; i < array.size(); i++) {
        if (array[i].isStr())
            result << QString::fromStdString(array[i].get_str());
        else
            result << QString::fromStdString(array[i].write());
    }
    return result;
}

/** The first address of a scriptPubKey object */
inline QString address(const UniValue& scriptPubKey)
{
    const QStringList addresses = strings(find_value(scriptPubKey, "addresses"));
    if (!addresses.isEmpty())
        return addresses.first();
    return str(scriptPubKey, "address");
}

} // namespace CoreJson

#endif // RAVEN_QT_COREJSON_H
