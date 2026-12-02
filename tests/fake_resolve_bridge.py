"""Test double for `resolve-transfer.py --serve`: same line protocol, no Resolve required."""
import json
import os
import sys
import time

if sys.argv[1:] != ["--serve"]:
    sys.exit(2)
frame = 86400
for line in sys.stdin:
    request = json.loads(line)
    response = {"id": request.get("id"), "ok": True}
    op = request.get("operation")
    if op == "ping":
        response["pong"] = True
    elif op == "playhead.get":
        frame += 1
        response.update({"frame": frame, "timecode": "", "timeline": "t1", "project": "p1", "pid": os.getpid()})
    elif op == "slow":
        time.sleep(float(request.get("seconds", 3)))
    elif op == "exit":
        sys.exit(0)
    elif op == "echo":
        response["value"] = request.get("value")
    else:
        response = {"id": request.get("id"), "ok": False, "error": "Unknown transfer request"}
    sys.stdout.write(json.dumps(response) + "\n")
    sys.stdout.flush()
