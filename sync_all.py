"""Sync all source files to VM and recompile."""
import paramiko
import os

VM_IP = "192.168.229.144"
VM_USER = "test"
VM_PASS = "123456"
VM_DIR = "/home/test/rip-sim"

SRC_DIR = "src"
FILES = ["types.h", "config.c", "init.c", "route.c", "rip.c", "neighbor.c", "console.c", "main.c", "Makefile",
         "r1.conf", "r2.conf", "r3.conf"]

ssh = paramiko.SSHClient()
ssh.set_missing_host_key_policy(paramiko.AutoAddPolicy())
ssh.connect(VM_IP, username=VM_USER, password=VM_PASS)
sftp = ssh.open_sftp()

for fname in FILES:
    local_path = os.path.join(SRC_DIR, fname)
    remote_path = f"{VM_DIR}/{fname}"
    with open(local_path, "r", encoding="utf-8") as f:
        content = f.read()
    with sftp.open(remote_path, "w") as f:
        f.write(content)
    print(f"  Synced: {fname}")

sftp.close()

# Recompile
stdin, stdout, stderr = ssh.exec_command(
    f"cd {VM_DIR} && make clean 2>/dev/null && make 2>&1")
out = stdout.read().decode()
err = stderr.read().decode()
print("\n--- Compilation ---")
print(out)
if err:
    print("STDERR:", err)

ssh.close()
print("\nSync + compile complete.")
