"""Comprehensive test of RIP router simulator on VM."""
import paramiko
import time

ssh = paramiko.SSHClient()
ssh.set_missing_host_key_policy(paramiko.AutoAddPolicy())
ssh.connect("192.168.229.144", username="test", password="123456")

def run(cmd):
    """Run a command and return stdout+stderr."""
    stdin, stdout, stderr = ssh.exec_command(cmd, timeout=10)
    out = stdout.read().decode(errors='replace')
    err = stderr.read().decode(errors='replace')
    return out + err

def run_bg(cmd):
    """Run in background via nohup, return immediately."""
    ssh.exec_command(f"nohup bash -c '{cmd}' > /dev/null 2>&1 &", timeout=5)

print("=" * 60)
print("Step 1: Kill old processes & clean up")
print("=" * 60)
run("pkill -f './router' 2>/dev/null; sleep 1; echo 'cleaned'")
time.sleep(1)

print("\n" + "=" * 60)
print("Step 2: Start R1, R2, R3")
print("=" * 60)
run_bg("cd /home/test/rip-sim && ./router r1.conf > /tmp/r1.log 2>&1")
run_bg("cd /home/test/rip-sim && ./router r2.conf > /tmp/r2.log 2>&1")
run_bg("cd /home/test/rip-sim && ./router r3.conf > /tmp/r3.log 2>&1")
print("All 3 routers started in background")
time.sleep(2)

print("\n" + "=" * 60)
print("Step 3: Check processes are running")
print("=" * 60)
ps_out = run("ps aux | grep router | grep -v grep")
print(ps_out if ps_out.strip() else "ERROR: No router processes found!")

print("\n" + "=" * 60)
print("Step 4: Check startup logs")
print("=" * 60)
for i in [1, 2, 3]:
    log = run(f"cat /tmp/r{i}.log")
    print(f"--- R{i} startup log ---")
    # Show first 15 lines
    lines = log.strip().split('\n')
    for line in lines[:15]:
        print(f"  {line}")
    if len(lines) > 15:
        print(f"  ... ({len(lines)} lines total)")
    print()

print("=" * 60)
print("Step 5: Wait for first periodic update (32 seconds)")
print("=" * 60)
for remaining in [25, 20, 15, 10, 5, 0]:
    if remaining > 0:
        print(f"  Waiting... {remaining}s left")
        time.sleep(5)
    else:
        print("  Done waiting.")

print("\n" + "=" * 60)
print("Step 6: Check logs for RIP activity")
print("=" * 60)
for i in [1, 2, 3]:
    log = run(f"cat /tmp/r{i}.log")
    lines = log.strip().split('\n')
    # Show periodic send and route update lines
    rip_lines = [l for l in lines if 'Periodic' in l or 'Route updated' in l or 'triggered' in l.lower()]
    print(f"--- R{i} RIP activity ({len(rip_lines)} events) ---")
    for line in rip_lines[:10]:
        print(f"  {line}")
    if len(rip_lines) > 10:
        print(f"  ... and {len(rip_lines)-10} more")
    print()

print("=" * 60)
print("Step 7: Telnet test — show route on each router")
print("=" * 60)
for port, rid in [(8080, 1), (8081, 2), (8082, 3)]:
    out = run(f"echo -e 'show route\\nquit' | nc -w 2 127.0.0.1 {port}")
    print(f"--- R{rid} (port {port}) show route ---")
    for line in out.strip().split('\n'):
        print(f"  {line}")
    print()

print("=" * 60)
print("Step 8: Telnet test — show neighbors on each router")
print("=" * 60)
for port, rid in [(8080, 1), (8081, 2), (8082, 3)]:
    out = run(f"echo -e 'show neighbors\\nquit' | nc -w 2 127.0.0.1 {port}")
    print(f"--- R{rid} (port {port}) show neighbors ---")
    for line in out.strip().split('\n'):
        print(f"  {line}")
    print()

print("=" * 60)
print("Step 9: Test link down / link up on R1")
print("=" * 60)
# First show route
out = run("echo -e 'show route\\nquit' | nc -w 2 127.0.0.1 8080")
print("R1 BEFORE link down neighbor 2:")
for line in out.strip().split('\n'):
    print(f"  {line}")

# Link down neighbor 2
out = run("echo -e 'link down 2\\nshow route\\nquit' | nc -w 2 127.0.0.1 8080")
print("\nR1 AFTER link down 2 + show route:")
for line in out.strip().split('\n'):
    print(f"  {line}")

# Link up
out = run("echo -e 'link up 2\\nshow route\\nquit' | nc -w 2 127.0.0.1 8080")
print("\nR1 AFTER link up 2 + show route:")
for line in out.strip().split('\n'):
    print(f"  {line}")

print("\n" + "=" * 60)
print("Step 10: Cleanup — kill all routers")
print("=" * 60)
run("pkill -f './router' 2>/dev/null")
time.sleep(1)
ps_out = run("ps aux | grep router | grep -v grep")
if ps_out.strip():
    print("WARNING: Some processes still running, force kill")
    run("pkill -9 -f './router' 2>/dev/null")
else:
    print("All router processes stopped.")

ssh.close()
print("\n" + "=" * 60)
print("TEST COMPLETE")
print("=" * 60)
