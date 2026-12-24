set pagination off
set remotetimeout unlimited
source ../gdb/zta.py
tbreak *kernel_failed
