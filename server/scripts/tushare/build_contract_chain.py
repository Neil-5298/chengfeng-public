"""
用 tuShare 合约列表 + 天勤 K 线 → 构建燃料油合约链
分步执行，支持断点续传
"""
import configparser, os, sys, sqlite3
import pandas as pd
from datetime import datetime
from tqsdk import TqApi, TqAuth

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))
cfg = configparser.ConfigParser()
cfg.read(os.path.join(ROOT, 'server', 'config', 'config.ini'))
u, p = cfg['tqsdk']['username'], cfg['tqsdk']['password']

CONTRACT_DIR = os.path.join(ROOT, 'data', 'tqsdk', 'contracts', 'fu')
os.makedirs(CONTRACT_DIR, exist_ok=True)

# Step 0: 从 tuShare 获取合约列表
print("读取 tuShare 合约列表...")
conn = sqlite3.connect(os.path.join(ROOT, 'data', 'tuShare', 'InstrumentData', 'SHFE.db'))
tu_contracts = pd.read_sql("SELECT ts_code, list_date, delist_date FROM FU WHERE list_date IS NOT NULL ORDER BY list_date", conn)
conn.close()

# 过滤：只取已上市且有下市日期的
tu_contracts = tu_contracts.dropna(subset=['list_date','delist_date'])
# 转为天勤格式：FU2509.SHF → SHFE.fu2509
def to_tq_code(ts_code):
    """FU2509.SHF → SHFE.fu2509"""
    parts = ts_code.split('.')
    code = parts[0]  # FU2509
    exchange = parts[1]  # SHF
    return f"SHFE.{code.lower()}"

tu_contracts['tq_code'] = tu_contracts['ts_code'].apply(to_tq_code)
# 只取 2016 年之后的合约
tu_contracts = tu_contracts[tu_contracts['list_date'].astype(str) >= '2016'].copy()

print(f"目标合约: {len(tu_contracts)} 个")
print(tu_contracts[['tq_code','list_date','delist_date']].tail(5))

# Step 1: 批量下载（只下载还没存的）
api = TqApi(auth=TqAuth(u, p))

all_data = {}
skipped = 0
for _, row in tu_contracts.iterrows():
    code = row['tq_code']
    csv_path = os.path.join(CONTRACT_DIR, f"{code.replace('.','_')}.csv")
    
    if os.path.exists(csv_path):
        df = pd.read_csv(csv_path, index_col=0, parse_dates=True)
        all_data[code] = df
        skipped += 1
        continue
    
    try:
        klines = api.get_kline_serial(code, 86400, data_length=500)
        df = pd.DataFrame(klines)
        df['datetime'] = pd.to_datetime(df['datetime'], unit='ns')
        df.set_index('datetime', inplace=True)
        df = df[df.index.year > 2000]
        
        if len(df) == 0:
            continue
            
        cols = ['open','high','low','close','volume','open_oi']
        df = df[[c for c in cols if c in df.columns]]
        df.columns = ['open','high','low','close','volume','open_oi'][:len(df.columns)]
        df.to_csv(csv_path)
        all_data[code] = df
        print(f"  {code}: {len(df)}根 [{df.index[0].date()} ~ {df.index[-1].date()}]")
    except Exception as e:
        print(f"  {code}: 跳过 ({str(e)[:50]})")

print(f"\n下载: {len(all_data)-skipped} 个新合约, 已有: {skipped} 个")

# Step 2: 构建合约链（按持仓量选主力）
print("\n构建合约链...")
frames = []
for code, df in all_data.items():
    if 'open_oi' in df.columns and len(df) > 1:
        v = df[['open_oi']].reset_index()
        v['code'] = code
        v['date'] = v['datetime'].dt.date
        frames.append(v)

if frames:
    combined = pd.concat(frames)
    # 每天持仓量最大的合约 = 主力
    daily_max = combined.loc[combined.groupby('date')['open_oi'].idxmax()]
    daily_max = daily_max[['date', 'code']].drop_duplicates('date').sort_values('date')
    
    chain_path = os.path.join(CONTRACT_DIR, 'contract_chain.csv')
    daily_max.to_csv(chain_path, index=False)
    print(f"合约链: {len(daily_max)} 天 → {chain_path}")
    print(f"范围: {daily_max.date.iloc[0]} ~ {daily_max.date.iloc[-1]}")
    print("最近15天主力合约:")
    print(daily_max.tail(15).to_string())

api.close()
print("\n✅ 完成!")
