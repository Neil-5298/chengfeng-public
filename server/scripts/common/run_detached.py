#!/usr/bin/env python3
"""
独立子进程启动器 —— 长耗时脚本彻底脱离 OpenClaw 会话
用法: python run_detached.py <script> [args...]
      python run_detached.py scripts/data/batch_all_varieties.py C PP

脚本在独立子进程中运行，输出写入日志文件，不受主会话超时影响。
日志路径: /tmp/chengfeng_detached/<timestamp>_<script>.log
PID 文件: /tmp/chengfeng_detached/<timestamp>_<script>.pid
"""
import subprocess, os, sys, time
from datetime import datetime, timezone, timedelta

BJT = timezone(timedelta(hours=8))
LOG_DIR = "/tmp/chengfeng_detached"
os.makedirs(LOG_DIR, exist_ok=True)

if len(sys.argv) < 2:
    print("用法: python run_detached.py <script> [args...]")
    sys.exit(1)

script = sys.argv[1]
args = sys.argv[2:]

ts = datetime.now(BJT).strftime("%Y%m%d_%H%M%S")
script_name = os.path.basename(script).replace('.py', '')
log_path = os.path.join(LOG_DIR, f"{ts}_{script_name}.log")
pid_path = os.path.join(LOG_DIR, f"{ts}_{script_name}.pid")

# 构建命令
# 自动查找虚拟环境
venv_python = os.path.join(os.path.dirname(__file__), '..', '..', '..', 'venv', 'bin', 'python')
venv_python = os.path.abspath(venv_python)
if os.path.exists(venv_python):
    cmd = [venv_python, script] + args
else:
    cmd = [sys.executable, script] + args

# 启动独立子进程
with open(log_path, 'w') as log_file:
    proc = subprocess.Popen(
        cmd,
        stdout=log_file,
        stderr=subprocess.STDOUT,
        stdin=subprocess.DEVNULL,
        start_new_session=True,   # 彻底脱离父进程
        cwd=os.getcwd()
    )

# 写 PID
with open(pid_path, 'w') as pf:
    pf.write(str(proc.pid))

print(f"✅ 已启动: {' '.join(cmd)}")
print(f"   PID: {proc.pid}")
print(f"   日志: {log_path}")
print(f"   检查: tail -f {log_path}")
print(f"   状态: kill -0 {proc.pid} 2>/dev/null && echo 运行中 || echo 已结束")
