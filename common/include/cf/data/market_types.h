// ===================================================================
// cf/data/market_types.h — 共享行情数据类型
// ===================================================================
//
// server(数据工具/质检) 与 backtest(回测引擎) 共用的行情值类型。
//
// 设计：
//   - 值语义（trivial），便于拷贝/传递与多线程
//   - datetime 统一为真 UTC epoch **毫秒**（见 cf/time/bjtime.h 口径）
//   - 字段顺序与 SQLite daily/min1 表列一致
//
// ===================================================================

#pragma once

#include <cstdint>

namespace cf::data {

/// 单根 K 线（日线/分钟线通用）。
struct Bar {
    int64_t datetime = 0;    ///< 真 UTC epoch 毫秒（北京时间已扣除 +8 偏移）
    double  open     = 0.0;
    double  high     = 0.0;
    double  low      = 0.0;
    double  close    = 0.0;
    double  volume   = 0.0;  ///< 成交量（手）
    double  openOi   = 0.0;  ///< 开盘持仓量（SQLite 列名 open_oi；部分表无此列时为 0）

    bool isValid()  const { return datetime > 0; }
    bool hasVolume() const { return volume > 0; }
};

} // namespace cf::data
