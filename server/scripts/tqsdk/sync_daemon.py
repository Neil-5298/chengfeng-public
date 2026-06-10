#!/usr/bin/env python3
"""天勤数据同步 Daemon — 常驻进程, TCP Socket 接收指令

监听 127.0.0.1:19528，每连接一行 JSON 指令，回复一行 JSON 结果。
启动时初始化 TqApi，保持连接，增量拉取写入 SQLite。
"""
import socket
import json
import threading
import sys
import os
import time
import sqlite3
import glob
import gc
from datetime import datetime, timezone, timedelta

# ── 根目录 & 配置 ──────────────────────
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))

import configparser
cfg = configparser.ConfigParser()
cfg.read(os.path.join(ROOT, 'server', 'config', 'config.ini'))
U = cfg['tqsdk']['username']
P = cfg['tqsdk']['password']

BJT = timezone(timedelta(hours=8))
DATA_DIR = os.path.join(ROOT, 'data', 'tqsdk', 'contracts')
PORT = 19528

# ── 交易时间判断 ───────────────────────
def is_trading_time():
    """判断当前是否在交易时段（日盘09-15 + 夜盘21-02:30，周一~周五）"""
    now = datetime.now(BJT)
    dow = now.weekday()  # 0=周一
    t = now.time()
    from datetime import time as dt_time
    if dow >= 5: return False  # 周六周日
    if dt_time(9,0) <= t <= dt_time(15,0): return True   # 日盘
    if t >= dt_time(21,0) or t <= dt_time(2,30): return True  # 夜盘
    return False

# ── 品种映射 ───────────────────────────
VARIETY_PREFIX = {
    'FU': 'SHFE.fu', 'MA': 'CZCE.MA', 'SC': 'INE.sc', 'RB': 'SHFE.rb',
    'HC': 'SHFE.hc', 'BU': 'SHFE.bu', 'AO': 'SHFE.ao', 'CF': 'CZCE.CF',
    'SA': 'CZCE.SA', 'FG': 'CZCE.FG', 'C': 'DCE.c', 'PP': 'DCE.pp',
}
VARIETY_DISPLAY = {
    'FU': '燃料油', 'MA': '甲醇', 'SC': '原油', 'RB': '螺纹钢',
    'HC': '热卷', 'BU': '沥青', 'AO': '氧化铝', 'CF': '棉花',
    'SA': '纯碱', 'FG': '玻璃', 'C': '玉米', 'PP': '聚丙烯',
}

DEFAULT_VARIETIES = ['FU', 'MA', 'SC', 'RB', 'HC', 'BU', 'AO', 'CF', 'SA', 'FG', 'C']


def to_bjt(df):
    """UTC → 北京时间 + 列标准化。
    源自 incremental_update.py 的 to_bjt() 函数。
    """
    import pandas as pd
    df['datetime'] = pd.to_datetime(df['datetime'], unit='ns')
    if df['datetime'].dt.tz is None:
        df['datetime'] = df['datetime'].dt.tz_localize('UTC').dt.tz_convert(BJT)
    df['datetime'] = df['datetime'].dt.tz_localize(None)
    df = df[df['datetime'].dt.year > 2000]
    df = df.rename(columns={'close_oi': 'open_oi'})
    cols = ['datetime', 'open', 'high', 'low', 'close', 'volume', 'open_oi']
    df = df[[c for c in cols if c in df.columns]]
    df = df.drop_duplicates(subset='datetime').sort_values('datetime')
    return df


def log(msg):
    """带时间戳的日志输出"""
    ts = datetime.now(BJT).strftime('%Y-%m-%d %H:%M:%S')
    print(f"[{ts}] {msg}", flush=True)


class SyncDaemon:
    """TCP daemon：接收 JSON 指令 → 调用 TqApi 增量同步 → 返回结果"""

    def __init__(self):
        self.api = None
        self.lock = threading.Lock()
        self._init_time = None

    def init_api(self):
        from tqsdk import TqApi, TqAuth
        log("正在连接天勤服务器...")
        self.api = TqApi(auth=TqAuth(U, P))
        self._init_time = datetime.now(BJT)
        log("TqApi 已连接")

    def close_api(self):
        if self.api is not None:
            try:
                self.api.close()
            except Exception:
                pass
            self.api = None

    def do_sync(self, varieties):
        """执行增量同步，返回结果 JSON dict。
        必须在 self.lock 保护下调用。
        """
        if self.api is None:
            self.init_api()

        results = []
        total_min1 = 0
        total_daily = 0

        for variety in varieties:
            v_upper = variety.upper()
            vdir = os.path.join(DATA_DIR, v_upper.lower())
            if not os.path.isdir(vdir):
                continue

            dbs = sorted(glob.glob(os.path.join(vdir, "*.db")))
            for db_path in dbs:
                name = os.path.basename(db_path).replace('.db', '')

                # 读合约信息
                conn = sqlite3.connect(db_path)
                c = conn.cursor()
                c.execute("SELECT value FROM contract_info WHERE key='ts_code'")
                r = c.fetchone()
                tq_code = r[0] if r else None
                if not tq_code:
                    conn.close()
                    continue

                # 读 min1/daily 最新时间
                try:
                    c.execute("SELECT MAX(datetime) FROM min1")
                    ml = c.fetchone()[0]
                    c.execute("SELECT MAX(datetime) FROM daily")
                    dl = c.fetchone()[0]
                except Exception:
                    conn.close()
                    continue
                conn.close()

                if not ml or not dl:
                    continue

                # 只处理活跃合约（日线最新在 7 天内）
                dl_str = str(dl)[:10]
                try:
                    dl_dt = datetime.strptime(dl_str, '%Y-%m-%d')
                except ValueError:
                    continue
                if (datetime.now(BJT) - timedelta(days=7)).date() > dl_dt.date():
                    continue

                added_min1 = 0
                added_daily = 0

                # ── 分钟线增量 ──
                m_latest = datetime.strptime(str(ml)[:19], '%Y-%m-%d %H:%M:%S')
                d_latest = datetime.strptime(str(dl)[:10] + ' 00:00:00', '%Y-%m-%d %H:%M:%S')

                try:
                    df_min = self.api.get_kline_data_series(
                        tq_code, 60,
                        start_dt=m_latest + timedelta(minutes=1),
                        end_dt=d_latest + timedelta(days=1))
                except Exception as e:
                    log(f"  ⚠ {name} 分钟线拉取失败: {e}")
                    df_min = None

                if df_min is not None and len(df_min) > 0:
                    import pandas as pd
                    df_min = to_bjt(df_min)
                    df_min = df_min[df_min['datetime'] > pd.to_datetime(m_latest)]
                    if len(df_min) > 0:
                        conn = sqlite3.connect(db_path)
                        try:
                            df_min.to_sql('min1', conn, if_exists='append', index=False)
                            conn.commit()
                            added_min1 = len(df_min)
                        except Exception as e:
                            if 'UNIQUE' not in str(e).upper():
                                log(f"  ⚠ {name} min1 写入错误: {e}")
                        conn.close()
                    del df_min
                    gc.collect()

                # ── 日线增量 ──
                try:
                    df_daily = self.api.get_kline_data_series(
                        tq_code, 86400,
                        start_dt=dl_dt + timedelta(days=1),
                        end_dt=datetime.now(BJT))
                except Exception as e:
                    log(f"  ⚠ {name} 日线拉取失败: {e}")
                    df_daily = None

                if df_daily is not None and len(df_daily) > 0:
                    import pandas as pd
                    df_daily = to_bjt(df_daily)
                    df_daily = df_daily[df_daily['datetime'] > pd.to_datetime(dl_dt)]
                    if len(df_daily) > 0:
                        conn = sqlite3.connect(db_path)
                        try:
                            df_daily.to_sql('daily', conn, if_exists='append', index=False)
                            conn.commit()
                            added_daily = len(df_daily)
                        except Exception as e:
                            if 'UNIQUE' not in str(e).upper():
                                log(f"  ⚠ {name} daily 写入错误: {e}")
                        conn.close()
                    del df_daily
                    gc.collect()

                # ── 刷新今日日线（盘中 O/H/L/C 实时变化）──
                if is_trading_time():
                    try:
                        today_start = datetime.now(BJT).replace(hour=0, minute=0, second=0, microsecond=0)
                        df_today = self.api.get_kline_data_series(
                            tq_code, 86400,
                            start_dt=today_start,
                            end_dt=datetime.now(BJT) + timedelta(days=1))
                    except Exception as e:
                        df_today = None

                    if df_today is not None and len(df_today) > 0:
                        import pandas as pd
                        df_today = to_bjt(df_today)
                        df_today = df_today[df_today['datetime'].dt.date == datetime.now(BJT).date()]
                        if len(df_today) > 0:
                            conn = sqlite3.connect(db_path)
                            try:
                                today_str = datetime.now(BJT).strftime('%Y-%m-%d 00:00:00')
                                conn.execute("DELETE FROM daily WHERE datetime = ?", (today_str,))
                                df_today.to_sql('daily', conn, if_exists='append', index=False)
                                conn.commit()
                            except Exception as e:
                                pass
                            conn.close()
                        del df_today

                if added_min1 > 0 or added_daily > 0:
                    display = VARIETY_DISPLAY.get(v_upper, v_upper)
                    results.append({
                        'variety': v_upper.lower(),
                        'name': name,
                        'display': display,
                        'min1': added_min1,
                        'daily': added_daily,
                    })
                    total_min1 += added_min1
                    total_daily += added_daily

        return {
            'ok': True,
            'min1_added': total_min1,
            'daily_added': total_daily,
            'updated_contracts': results,
        }

    # ── 客户端处理 ──────────────────────

    def handle_client(self, conn, addr):
        """处理单个 TCP 客户端连接（在独立线程中运行）"""
        buffer_ = ''
        try:
            while True:
                data = conn.recv(4096)
                if not data:
                    break
                buffer_ += data.decode('utf-8')
                while '\n' in buffer_:
                    line, buffer_ = buffer_.split('\n', 1)
                    line = line.strip()
                    if not line:
                        continue

                    try:
                        req = json.loads(line)
                    except json.JSONDecodeError:
                        conn.sendall(json.dumps({'ok': False, 'error': 'Invalid JSON'}).encode() + b'\n')
                        continue

                    action = req.get('action', '')
                    if action == 'ping':
                        resp = {'pong': True}
                        if self._init_time:
                            resp['uptime_seconds'] = int(
                                (datetime.now(BJT) - self._init_time).total_seconds())
                        conn.sendall(json.dumps(resp, ensure_ascii=False).encode() + b'\n')

                    elif action == 'sync':
                        varieties = req.get('varieties', [])
                        if not varieties:
                            varieties = DEFAULT_VARIETIES
                        elif isinstance(varieties, str):
                            varieties = [x.strip() for x in varieties.split(',') if x.strip()]

                        log(f"收到同步请求: {varieties}")
                        with self.lock:
                            result = self.do_sync(varieties)
                        log(f"同步完成: +{result['min1_added']}分 +{result['daily_added']}日 "
                            f"({len(result['updated_contracts'])} 个合约)")
                        conn.sendall(json.dumps(result, ensure_ascii=False).encode() + b'\n')

                    elif action == 'status':
                        resp = {
                            'ok': True,
                            'status': {
                                'running': True,
                                'uptime_seconds': int((datetime.now(BJT) - self._init_time).total_seconds()) if self._init_time else 0,
                                'api_connected': self.api is not None,
                                'data_dir': DATA_DIR,
                            }
                        }
                        conn.sendall(json.dumps(resp, ensure_ascii=False).encode() + b'\n')

                    else:
                        conn.sendall(json.dumps({
                            'ok': False, 'error': f'Unknown action: {action}'
                        }, ensure_ascii=False).encode() + b'\n')

        except ConnectionResetError:
            pass
        except Exception as e:
            log(f"客户端 {addr} 异常: {e}")
        finally:
            try:
                conn.close()
            except Exception:
                pass

    # ── 主循环 ──────────────────────────

    def run(self):
        log(f"启动中... 监听 127.0.0.1:{PORT}")
        server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        server.bind(('127.0.0.1', PORT))
        server.listen(5)
        log(f"已启动, PID={os.getpid()}")

        while True:
            try:
                conn, addr = server.accept()
                log(f"新连接: {addr}")
                t = threading.Thread(target=self.handle_client, args=(conn, addr))
                t.daemon = True
                t.start()
            except KeyboardInterrupt:
                log("收到中断信号，正在退出...")
                self.close_api()
                break
            except Exception as e:
                log(f"accept 异常: {e}")
                time.sleep(1)


if __name__ == '__main__':
    daemon = SyncDaemon()
    daemon.run()
