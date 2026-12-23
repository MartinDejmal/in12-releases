using System;
using System.IO;
using System.Linq;
using System.Net;
using System.Text;
using System.Text.RegularExpressions;
using System.Web.Script.Serialization;
using System.Windows.Forms;
using System.Security.Cryptography;
using System.Threading;
using Json = System.Collections.Generic.Dictionary<string,object>;

[assembly:System.Reflection.AssemblyVersion("2.0.3.0")]
class Updater {
    const string Lab="IN12-HV1.0-LOCAL-I1-LAB-4M1M", Trial="IN12-HV1.0-TRIAL-I2E-4M1M";
    static string origin, token, profile;
    static bool sent;
    static JavaScriptSerializer json=new JavaScriptSerializer {MaxJsonLength=16384};
    static void Check(bool ok,string msg) { if(!ok) throw new InvalidDataException(msg); }
    static string Ask(string msg) { Console.Write(msg+" "); return (Console.ReadLine()??"").Trim(); }
    static string Hash(byte[] b) {
        using(var sha=SHA256.Create()) return BitConverter.ToString(sha.ComputeHash(b)).Replace("-","").ToLowerInvariant();
    }
    static Json Call(string path,string form=null,byte[] image=null) {
        var req=(HttpWebRequest)WebRequest.Create(origin+"/"+path);
        req.Proxy=null; req.AllowAutoRedirect=false; req.KeepAlive=false;
        req.Timeout=req.ReadWriteTimeout=image==null?6000:120000;
        req.Headers["Origin"]=origin; req.Headers["X-IN12"]="1";
        if(token!=null && path.StartsWith("api/")) req.Headers["X-IN12-Session"]=token;
        if(form!=null || image!=null) {
            req.Method="POST";
            req.ServicePoint.Expect100Continue=false;
            var body=Encoding.ASCII.GetBytes(form??"");
            req.ContentType="application/x-www-form-urlencoded";
            if(image!=null) {
                string b="----IN12"+Guid.NewGuid().ToString("N");
                req.ContentType="multipart/form-data; boundary="+b;
                req.Headers["X-IN12-Size"]=image.Length.ToString();
                req.Headers["X-IN12-SHA256"]=Hash(image);
                req.Headers["X-IN12-Target"]="lab"; req.Headers["X-IN12-Confirm"]="1";
                body=Encoding.ASCII.GetBytes("--"+b+"\r\nContent-Disposition: form-data; name=\"firmware\"; filename=\"in12.bin\"\r\nContent-Type: application/octet-stream\r\n\r\n")
                    .Concat(image).Concat(Encoding.ASCII.GetBytes("\r\n--"+b+"--\r\n")).ToArray();
                req.AllowWriteStreamBuffering=false;
            }
            req.ContentLength=body.Length;
            using(var s=req.GetRequestStream()) s.Write(body,0,body.Length);
        }
        using(var r=(HttpWebResponse)req.GetResponse()) {
            Check(r.StatusCode==HttpStatusCode.OK,"Neočekávaná odpověď.");
            if(path=="debug") profile=r.Headers["X-IN12-Profile"];
            using(var reader=new StreamReader(r.GetResponseStream())) {
                var buf=new char[16385];
                var n=reader.ReadBlock(buf,0,buf.Length);
                return json.Deserialize<Json>(new string(buf,0,n));
            }
        }
    }
    static void Validate(byte[] data) {
        Check(data.Length>=0x1020 && data.Length<=1044464 && data.Length%16==0 &&
            BitConverter.ToUInt32(data,0)==0x400202e9 && BitConverter.ToUInt32(data,4096)==0x400205e9 &&
            BitConverter.ToUInt32(data,4112)==data.Length &&
            Encoding.ASCII.GetString(data,4096,data.Length-4096).Contains(Lab+"\0"),"Neplatný lokální obraz HV1.0.");
    }
    static void Run() {
        string ip=Ask("IP adresa hodin:");
        IPAddress addr;
        Check(IPAddress.TryParse(ip,out addr) && addr.ToString()==ip &&
            Regex.IsMatch(ip,@"^(10|192\.168|172\.(1[6-9]|2[0-9]|3[01]))\."),"Zadejte soukromou IPv4 adresu.");
        origin="http://"+ip;
        var d=Call("debug");
        Check((profile==Lab || (profile==Trial && (bool)d["trialConfirmed"])) &&
            (int)d["flashBytes"]==4194304 && (string)d["ota"]=="local" &&
            Regex.IsMatch((string)d["imageSha256"],"^[a-f0-9]{64}$") &&
            Regex.IsMatch((string)d["build"],@"^2\.0(-lab|\.\d+)?$"),"Vyžaduje potvrzenou IN-12 HV1.0 řady 2.0 s místní OTA.");
        Console.WriteLine("IN-12 HV1.0  •  "+d["build"]+"  •  "+profile);
        if(profile==Trial) Console.WriteLine("Instalací skončí automatický návrat na SV1.2.");
        byte[] image;
        string bundled=Path.Combine(AppDomain.CurrentDomain.BaseDirectory,"IN12-HV1.0-2.0.3.bin");
        if(File.Exists(bundled)) {
            Check(new FileInfo(bundled).Length==448512,"Nesprávná délka přiloženého souboru.");
            image=File.ReadAllBytes(bundled);
        } else using(var dlg=new OpenFileDialog{Title="Vyberte firmware IN-12 2.0.3",Filter="Firmware (*.bin)|*.bin"}) {
            if(dlg.ShowDialog()!=DialogResult.OK) return;
            Check(new FileInfo(dlg.FileName).Length<=1044464,"Soubor je příliš velký.");
            image=File.ReadAllBytes(dlg.FileName);
        }
        Validate(image);
        string sha=Hash(image);
        Console.WriteLine(image.Length+" B  •  SHA-256\n"+sha);
        Check(sha=="382104874800f7a2d9035fa532d6b321c21f0792f2533a5838516666bced6410","Soubor neodpovídá vydání IN-12 2.0.3.");
        Check(sha!=(string)d["imageSha256"],"Tento obraz už běží.");
        if(Ask("Porovnejte otisk s důvěryhodným zdrojem. Pro párování napište ANO:")!="ANO") return;
        Check((bool)Call("api/pair/open","")["ok"],"Párování není dostupné.");
        string code=Ask("Kód z displeje (4 číslice do 60 s):");
        Check(Regex.IsMatch(code,"^[0-9]{4}$"),"Neplatný formát kódu.");
        token=(string)Call("api/pair","code="+code)["token"];
        var settings=Call("api/settings");
        var alerts=Call("api/alerts");
        Check(settings.ContainsKey("ntpServer") && alerts.ContainsKey("mode1"),"Neznámý formát zálohy.");
        string folder=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"IN12","Zalohy");
        Directory.CreateDirectory(folder);
        string file=Path.Combine(folder,"IN12-"+DateTime.Now.ToString("yyyyMMdd-HHmmss-fff")+".json");
        var backup=json.Serialize(new {ip,build=d["build"],settings,alerts});
        using(var s=new StreamWriter(new FileStream(file,FileMode.CreateNew,FileAccess.Write))) s.Write(backup);
        Check(File.ReadAllText(file)==backup,"Ověření zálohy selhalo.");
        Console.WriteLine("Záloha: "+file);
        if(Ask("Ověřte napájení. Pro jednorázový zápis na "+ip+" bez automatického návratu napište NAHRAT:")!="NAHRAT") return;
        var f=Call("api/firmware");
        Check((bool)f["ready"] && (string)f["state"]=="idle" && (int)f["freeBytes"]>=image.Length &&
            (int)f["flashBytes"]==4194304 && Equals(f["bootId"],d["bootId"]),"Hodiny nejsou připravené nebo chybí místo.");
        Console.WriteLine("Zápis a restart. Neodpojujte napájení.");
        sent=true;
        try { Check((bool)Call("api/firmware",null,image)["ok"],"Chybí potvrzení."); }
        catch(Exception) { Console.WriteLine("Přenos nepotvrzen. Pouze kontroluji start."); }
        token=null;
        var end=DateTime.UtcNow.AddMinutes(3);
        while(DateTime.UtcNow<end) {
            Thread.Sleep(4000);
            Json now;
            try { now=Call("debug"); } catch(Exception) { continue; }
            if(Equals(now["bootId"],d["bootId"])) continue;
            Check(profile==Lab && (string)now["imageSha256"]==sha,"Jiný obraz po restartu.");
            var health=Call("api/rescue");
            if(Equals(health["bootId"],now["bootId"]) && (bool)health["healthy"] && !(bool)health["rescue"]) {
                Console.WriteLine("Ověřen start a SHA-256. Verze "+now["build"]+". Ve webovém nastavení ihned stáhněte rescue.json. Zkontrolujte čas a budíky."); return;
            }
        }
        throw new TimeoutException("Start nebyl ověřen.");
    }
    [STAThread] static int Main() {
        Console.OutputEncoding=new UTF8Encoding(false);
        Console.WriteLine("IN-12   /   Místní aktualizace 2.0.3\nPouze důvěryhodná domácí síť a ověřený soubor BIN.");
        try { Run(); return 0; }
        catch(Exception ex) {
            Console.WriteLine(ex.Message);
            Console.WriteLine(sent?"Neopakujte zápis. Zkontrolujte web hodin a adresu v routeru.":"Firmware nebyl odeslán.");
            return 1;
        } finally {
            if(!sent && token!=null) try { Call("api/logout",""); } catch(Exception) {}
            Ask("Enter ukončí program.");
        }
    }
}
