"""Windows loopback test. Replace only destination and backup folder."""
import hashlib, http.server, json, os, pathlib, subprocess, tempfile, threading

source = pathlib.Path("tools/Updater.cs").read_text(encoding="utf-8-sig")
lab = "IN12-HV1.0-LOCAL-I1-LAB-4M1M"
image = pathlib.Path(".pio/build/in12-lab/firmware.bin").read_bytes()
sha = hashlib.sha256(image).hexdigest()

class Clock(http.server.BaseHTTPRequestHandler):
    def log_message(self,*args): pass
    def do_GET(self):
        global count
        body = self.rfile.read(int(self.headers.get("Content-Length",0)))
        if self.path == "/api/firmware" and self.command == "POST":
            assert self.headers["X-IN12-SHA256"] == sha
            assert self.headers["X-IN12-Session"] == "session"
            assert body.split(b"\r\n\r\n",1)[1][:len(image)] == image
            count += 1
            if scenario == "lost": return
        boot = "bbbbbbbb" if count else "aaaaaaaa"
        replies = {
            "/debug": dict(bootId=boot,build="2.0.3" if count else "2.0.2",flashBytes=4194304,ota="local",
                           imageSha256=sha if count and scenario!="wrong" else "0"*64),
            "/api/pair/open":dict(ok=True), "/api/pair":dict(token="session"),
            "/api/settings":dict(ntpServer="test"), "/api/alerts":dict(mode1=1),
            "/api/firmware":dict(ready=True,ok=True,state="idle",bootId=boot,
                                 flashBytes=4194304,freeBytes=1 if scenario=="small" else 503808),
            "/api/rescue":dict(bootId=boot,healthy=True,rescue=False),"/api/logout":dict(ok=True)
        }
        self.send_response(200)
        self.send_header("X-IN12-Profile",lab)
        self.end_headers()
        self.wfile.write(json.dumps(replies[self.path]).encode())
    do_POST = do_GET

with tempfile.TemporaryDirectory() as folder, http.server.HTTPServer(("127.0.0.1",0),Clock) as server:
    threading.Thread(target=server.serve_forever,daemon=True).start()
    source = source.replace('"http://"+ip',f'"http://127.0.0.1:{server.server_port}"')
    source = source.replace("Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData)",'"."')
    path = pathlib.Path(folder)
    (path/"IN12-HV1.0-2.0.3.bin").write_bytes(image)
    (path/"mock.cs").write_text(source,encoding="utf-8-sig")
    subprocess.run([os.environ["WINDIR"]+r"\Microsoft.NET\Framework64\v4.0.30319\csc.exe","/nologo",
                    "/r:System.Web.Extensions.dll","/r:System.Windows.Forms.dll","mock.cs"],cwd=path,check=True)
    for scenario in ("pass","lost","wrong","small","cancel"):
        count = 0
        confirm = "NE" if scenario=="cancel" else "NAHRAT"
        result = subprocess.run([path/"mock.exe"],cwd=path,input=f"192.168.1.1\nANO\n0000\n{confirm}\n\n".encode(),
                                capture_output=True,timeout=20)
        assert count == int(scenario not in ("small","cancel")),result.stdout
        assert result.returncode == int(scenario in ("wrong","small")),result.stdout
        if scenario in ("pass","lost"): assert b"Verze 2.0.3" in result.stdout, result.stdout
        print(scenario,"OK")
    assert len(list(path.rglob("*.json")))==5
    (path/"IN12-HV1.0-2.0.3.bin").write_bytes(image[:-1]+bytes([image[-1]^1]))
    bad = subprocess.run([path/"mock.exe"],cwd=path,input=b"192.168.1.1\n\n",capture_output=True,timeout=10)
    assert bad.returncode==1 and b"2.0.3" in bad.stdout and not count
    print("altered file OK")
    server.shutdown()
