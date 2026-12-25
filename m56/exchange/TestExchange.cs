using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Text;
using System.IO;
using System.Linq;
using System.Threading;
using System.Net;
using System.Net.Sockets;
using System.Web.Script.Serialization;
using Map=System.Collections.Generic.Dictionary<string,object>;
using P=System.IO.Path;
using D=System.IO.Directory;
using F=System.IO.File;

partial class TestExchange {
    static readonly string Bin=AppDomain.CurrentDomain.BaseDirectory;
    static readonly string Lab=P.Combine(Bin,"round-"+DateTime.UtcNow.ToString("yyyyMMdd-HHmmss-fff"));
    static readonly UTF8Encoding U=new UTF8Encoding(false,true);
    static readonly JavaScriptSerializer Js=new JavaScriptSerializer();
    static List<string> cases=new List<string>();
    const string Id="loopback";
    static void Assert(bool ok,string name){
        if(!ok)throw new Exception("FAIL "+name);
        Console.WriteLine("PASS "+name);cases.Add(name);
    }
    static void Reject(Action f,string expected){
        try {f();}
        catch(InvalidDataException e){Assert(e.Message==expected,expected);return;}
        throw new Exception("permitted "+expected);
    }
    static string Root(string role){return P.Combine(Lab,role);}
    static string Plugin(string role){return P.Combine(Root(role),"plugins","stellaris-ai-player");}
    static string Input(string role){return P.Combine(Plugin(role),"m56-"+Id+".jsonl");}
    static string Evidence(string role){return P.Combine(Root(role),"M56-evidence",Id,role);}
    static string Config(string role){return P.Combine(Plugin(role),"m56-run.json");}
    static Map Run(string role){return Exchange.Parse(F.ReadAllBytes(Config(role)));}
    static string Exe(string role){return P.Combine(Root(role),"exchange","Exchange.exe");}
    static void Prepare(string role){
        var dir=Root(role);
        D.CreateDirectory(P.GetDirectoryName(Exe(role)));D.CreateDirectory(Plugin(role));
        F.Copy(P.Combine(Bin,"Exchange.exe"),Exe(role));
        F.WriteAllText(P.Combine(dir,"role.txt"),role);
        F.WriteAllText(P.Combine(dir,".isolated-exchange"),"");
        F.WriteAllText(P.Combine(Plugin(role),"stellaris_ai_player.dll"),"mock existence only");
        F.WriteAllText(P.Combine(dir,"dlc_load.json"),"{\"enabled_mods\":[\"mod/ugc_123.mod\",\"mod/private-local-name.mod\"]}");
        D.CreateDirectory(P.Combine(dir,"plugins","stellaris-perf"));
        F.WriteAllText(P.Combine(dir,"plugins","stellaris-perf","stl-plugin.json"),"{\"version\":\"0.8.0\"}");
    }
    static Process Call(string role,string action,string stdin=""){
        var start=new ProcessStartInfo(Exe(role),action+" --isolated \""+Root(role)+"\""){
            CreateNoWindow=true,UseShellExecute=false,WorkingDirectory=Root(role),
            RedirectStandardInput=true,RedirectStandardOutput=true,RedirectStandardError=true
        };
        start.EnvironmentVariables.Clear();
        foreach(var k in new[]{"TEMP","TMP","SystemRoot","windir","APPDATA","LOCALAPPDATA","PROGRAMDATA","USERPROFILE"})
            start.EnvironmentVariables[k]=Environment.GetEnvironmentVariable(k);
        start.EnvironmentVariables["PATH"]=Environment.SystemDirectory;
        var p=Process.Start(start);
        p.StandardInput.Write(stdin);p.StandardInput.Close();return p;
    }
    static string Finish(Process p){
        if(!p.WaitForExit(15000))throw new Exception("exit timeout");
        var output=p.StandardOutput.ReadToEnd();
        if(p.ExitCode!=0)throw new Exception(p.StandardError.ReadToEnd()+"\n"+output.Split('\n')[0]);
        p.Dispose();return output;
    }
    static Map Row(string role,int n=1,string phase="before"){
        var m=Run(role);
        m["session_id"]=role+"-123";m["pid"]=role=="Host"?123:456;
        m["operation_id"]="op"+n;m["command_id"]="cmd"+n;m["tick"]=n;m["game_date"]="2200.01.01";
        m["monotonic_ms"]=n+(role=="Host"?0:500);m["stage"]=phase;m["world_verified"]=true;
        m["controllers"]=new Map{{"a","human"},{"b","human"},{"c","ai"}};
        m["state"]=new Map{{"country_id",2},{"event","execute"},{"queue_id",0},{"planet_id",0},{"order_count",0},{"amount_raw","-500"}};
        return m;
    }
    static string PairRows(string role,int n=1,Map end=null){
        return Js.Serialize(Row(role,n))+"\n"+Js.Serialize(end??Row(role,n,"after"))+"\n";
    }
    static Map Report(string role){
        var path=P.Combine(Evidence(role),"report.json");
        return (Map)Js.DeserializeObject(U.GetString(Exchange.ReadShared(path)));
    }
    static void WaitFor(string name,Func<bool> f,params Process[] processes){
        for(int i=0;i<100;i++){
            foreach(var p in processes)if(p.HasExited)throw new Exception("exit "+Finish(p));
            try{if(f()){Assert(true,name);return;}}
            catch(IOException){}
            Thread.Sleep(200);
        }
        throw new Exception("timeout "+name+"\n"+(F.Exists(P.Combine(Evidence("Host"),"report.json"))?Js.Serialize(Report("Host")):"no Host report"));
    }
    static void Stop(string role,Process p){
        if(p==null)return;
        F.WriteAllText(P.Combine(Root(role),".finish"),"");
        F.WriteAllText(P.Combine(Lab,role+"-"+Guid.NewGuid().ToString("N")+".log"),Finish(p));
        F.Delete(P.Combine(Root(role),".finish"));
    }
    static void Live(){
        var listener=new TcpListener(IPAddress.Loopback,0);listener.Start();
        int port=((IPEndPoint)listener.LocalEndpoint).Port;listener.Stop();
        string result=Finish(Call("Host","pair",Id+"\nS1\nworld1\n0\n1\n2\n127.0.0.1\n127.0.0.1\n"+port+"\n1234\n"));
        string ticket=result.Trim().Split('\n').Last().Trim();
        var stale=P.Combine(Plugin("Peer"),"m56-"+Id+".finish");
        F.WriteAllText(stale,"");
        using(var blocked=Call("Peer","pair",ticket+"\n1234\n")){
            Assert(blocked.WaitForExit(10000)&&blocked.ExitCode!=0&&blocked.StandardError.ReadToEnd().Contains("use_fresh_run_id"),"orphan stop marker blocks reuse");
        }
        F.Delete(stale);
        Finish(Call("Peer","pair",ticket+"\n1234\n"));
        Assert((string)Run("Peer")["test_run_id"]==Id,"actual executable pairing");
        F.WriteAllText(Input("Host"),PairRows("Host"),U);
        F.WriteAllText(Input("Peer"),PairRows("Peer"),U);
        Process h=null,p=null;
        try {
            h=Call("Host","run");p=Call("Peer","run");
            WaitFor("TLS loopback full path",()=> (string)Report("Host")["classification"]=="consistent" &&
                (string)Report("Peer")["classification"]=="transfer_acknowledged",h,p);
            var report=Report("Host");
            Assert(F.Exists(P.Combine(Evidence("Host"),"field-check.txt"))&&
                Equals(((Map)Js.DeserializeObject(U.GetString(Exchange.ReadShared(P.Combine(Evidence("Host"),"field-check.json")))))["received"],2),
                "automatic checklist refresh sees real TLS delivery");
            var env=(Map)((Map)report["other_environment"])["configured"];
            Assert((string)env["mods"]=="123:unknown" && (string)env["performance_manifest"]=="0.8.0" && !Js.Serialize(report).Contains("private-local-name"),"minimal environment");
            Assert(F.ReadAllBytes(Exchange.Chunk(P.Combine(Evidence("Host"),"received"),1)).SequenceEqual(Exchange.Encode(Row("Peer"))),"unaltered stored bytes");
            F.Copy(P.Combine(Evidence("Host"),"report.json"),P.Combine(Lab,"initial.json"));
            Stop("Host",h);h=null;
            F.AppendAllText(Input("Host"),PairRows("Host",2),U);
            F.AppendAllText(Input("Peer"),PairRows("Peer",2),U);
            WaitFor("Peer spooling while Host offline",()=> (string)Report("Peer")["classification"]=="collection_or_transfer_failure" &&
                (int)Report("Peer")["local_segments"]==4,p);
            h=Call("Host","run");
            WaitFor("resume after receiver restart",()=> (string)Report("Host")["classification"]=="consistent"&&(int)Report("Host")["paired"]==2,h,p);
            WaitFor("sender has acknowledged full prefix",()=> Equals(Report("Peer")["acknowledged"],4),h,p);
            Stop("Peer",p);p=null;
            int duplicates=(int)Report("Host")["duplicates"];
            p=Call("Peer","run");
            // Resume verifies the last acknowledged row against the stored bytes.
            // Replaying all four would lose the benefit of the durable checkpoint.
            WaitFor("sender restart verifies only prefix tail and retains all stored rows",()=>{
                var host=Report("Host");
                var peer=Report("Peer");
                return Equals(host["duplicates"],duplicates+1)&&Equals(host["received"],4)&&
                    Equals(host["paired"],2)&&Equals(host["gap_count"],0)&&
                    Equals(peer["classification"],"transfer_acknowledged")&&Equals(peer["acknowledged"],4);
            },h,p);
            var bad=Row("Peer",3,"after");((Map)bad["state"])["amount_raw"]=-800;
            F.AppendAllText(Input("Host"),PairRows("Host",3),U);
            F.AppendAllText(Input("Peer"),PairRows("Peer",3,bad),U);
            WaitFor("reported divergence",()=> (string)Report("Host")["classification"]=="divergent",h,p);
            F.Copy(P.Combine(Evidence("Host"),"report.json"),P.Combine(Lab,"divergent.json"));
            F.AppendAllText(Input("Peer"),"{\"foreign\":\"private-local-name\"}\n",U);
            WaitFor("bad input is quarantined and invalidates grade",()=> (string)Report("Host")["classification"]=="collection_or_transfer_failure" &&
                (string)Report("Host")["reason"]=="peer_capture_error",h,p);
            Assert(!F.Exists(Exchange.Chunk(P.Combine(Evidence("Host"),"received"),7)),"malformed content never uploaded");
        } finally {
            try{Stop("Peer",p);}finally{Stop("Host",h);}
        }
    }
    static void Publish(string file,byte[] data){
        string next=file+".new";
        F.WriteAllBytes(next,data);
        if(F.Exists(file))F.Replace(next,file,null);else F.Move(next,file);
    }
    static void P0Loopback(){
        const string id="p0round";
        var listener=new TcpListener(IPAddress.Loopback,0);listener.Start();
        int port=((IPEndPoint)listener.LocalEndpoint).Port;listener.Stop();
        using(var invalid=Call("Host","pair","invalid\nP0\nworld2\n1\n2\n1\n")){
            Assert(invalid.WaitForExit(10000)&&invalid.ExitCode!=0&&invalid.StandardError.ReadToEnd().Contains("country_roster"),
                "Host pairing rejects duplicate country ID before creating a code");
        }
        string result=Finish(Call("Host","pair",id+"\nP0\nworld2\n0\n1\n2\n127.0.0.1\n127.0.0.1\n"+port+"\n1234\n"));
        string ticket=result.Trim().Split('\n').Last().Trim();
        var bad=Exchange.Parse(Convert.FromBase64String(ticket));
        var ids=(Map)bad["run"];ids["a"]=2;ids["c"]=2;
        using(var invalid=Call("Peer","pair",Convert.ToBase64String(Exchange.Encode(bad))+"\n1234\n")){
            Assert(invalid.WaitForExit(10000)&&invalid.ExitCode!=0&&invalid.StandardError.ReadToEnd().Contains("country_roster"),
                "Peer pairing rejects duplicate country ID");
        }
        Finish(Call("Peer","pair",ticket+"\n1234\n"));
        var roles=new[]{"Host","Peer"};
        Func<string,string,string> side=(role,suffix)=>P.Combine(Plugin(role),"m56-"+id+"."+suffix);
        Func<string,string,string> evidence=(role,name)=>P.Combine(Root(role),"M56-evidence",id,role,name+".json");
        Func<string,Map> report=role=>(Map)Js.DeserializeObject(U.GetString(Exchange.ReadShared(evidence(role,"report"))));
        foreach(string role in roles){
            var rows=NativeSequence(role,1);
            F.WriteAllText(side(role,"jsonl"),String.Concat(rows.Rows.Select(r=>Js.Serialize(r)+"\n")),U);
            var health=SealHealth(role);
            health["closed"]=health["complete"]=false;
            Publish(side(role,"progress.json"),Exchange.Encode(health));
        }
        Func<string,int> echo=role=>{
            var path=side(role,"p0.in.json");
            return F.Exists(path)?(int)((Map)Js.DeserializeObject(U.GetString(Exchange.ReadShared(path))))["beat"]:0;
        };
        Action<string,int,bool> output=(role,version,seal)=>{
            bool host=role=="Host";
            var frame=new{build=Exchange.Build,profile="4.6.2-6B12A621",run=id,host=host,members=new[]{5,6},
                site_choices=true,action_profiles=new uint[]{1,2,4,8,0xffffffff},
                ids=new[]{0,1,2},epoch=host?8:3,turns=new[]{new[]{4,55,6,7,10,11,20,21,30,31,seal?16:6}},boot=role,beat=version*100,
                echo=host?"Peer":"Host",echo_beat=echo(role),hooks=7,adapters=0xffffffffL,version=version,mask=seal?0:7,
                boundary=new{scope="full_strategy",phase=5,revoked=false,effective_turn=6,release_turn=seal?16:0,applied_turn=6,released_turn=seal?16:0,tail_turn=seal?18:0,witness=new[]{4,55,6,7,10,11,20,21,30,31,seal?16:6}},
                hold="fixture-hold",release=seal?"fixture-release":"",seal=seal,interceptions=new{construction=0,research=0},events=new object[0]};
            Publish(side(role,"p0.out.json"),Exchange.Encode(frame));
        };
        Func<bool> received=()=>roles.All(role=>{
            string other=role=="Host"?"Peer":"Host";
            byte[] sent=Exchange.ReadShared(side(role,"p0.out.json"));
            return sent.SequenceEqual(Exchange.ReadShared(side(other,"p0.in.json")))&&
                sent.SequenceEqual(Exchange.ReadShared(evidence(role,"p0-local")))&&
                sent.SequenceEqual(Exchange.ReadShared(evidence(other,"p0-remote")));
        });
        Process hostProcess=null,peerProcess=null;
        try{
            hostProcess=Call("Host","run");peerProcess=Call("Peer","run");
            WaitFor("P0 capture without a DLL status frame",()=>Equals(report("Host")["received"],4),hostProcess,peerProcess);
            foreach(string role in roles)output(role,1,false);
            WaitFor("P0 two production EXEs preserve both DLL status frames and evidence bytes over TLS",received,hostProcess,peerProcess);
            // Deliberately deny replacement of one test segment for longer
            // than the legacy lease. TLS control must still carry fresh bytes.
            var extra=NativeSequence("Peer",1,2,3);
            using(var block=new FileStream(Exchange.Chunk(P.GetDirectoryName(evidence("Host","report"))+"\\received",5),
                FileMode.CreateNew,FileAccess.ReadWrite,FileShare.None,1024,FileOptions.DeleteOnClose)){
                F.AppendAllText(side("Peer","jsonl"),String.Concat(extra.Rows.Skip(4).Select(r=>Js.Serialize(r)+"\n")),U);
                var progress=SealHealth("Peer");
                progress["offered"]=progress["written"]=progress["projected"]=12;
                progress["closed"]=progress["complete"]=false;
                Publish(side("Peer","progress.json"),Exchange.Encode(progress));
                WaitFor("P0 stalled diagnostic persistence leaves a numbered backlog",
                    ()=>Equals(report("Host")["remote_advertised"],12)&&Equals(report("Host")["received"],4),hostProcess,peerProcess);
                var watch=Stopwatch.StartNew();
                var before=(int)((Map)report("Host")["control_transport"])["frames"];
                int sent=0;
                while(watch.ElapsedMilliseconds<7000){
                    foreach(string role in roles){
                        var frame=(Map)Js.DeserializeObject(U.GetString(Exchange.ReadShared(side(role,"p0.out.json"))));
                        frame["beat"]=101+sent;frame["echo_beat"]=echo(role);Publish(side(role,"p0.out.json"),Exchange.Encode(frame));
                    }
                    sent++;Thread.Sleep(300);
                }
                WaitFor("P0 both directions still update during stalled numbered ACK",received,hostProcess,peerProcess);
                var row=report("Host");
                var transport=(Map)row["control_transport"];
                Assert((int)transport["frames"]>=before+12&&Equals(row["received"],4)&&
                    (int)transport["max_gap_ms"]<6500,"P0 control continues for >6.5s despite diagnostics backlog");
                F.WriteAllBytes(P.Combine(Lab,"backlog.json"),Exchange.Encode(new{elapsed_ms=watch.ElapsedMilliseconds,
                    frame_count_start=before,updates=sent,transport=transport,synthetic=true,game=false}));
            }
            WaitFor("P0 stalled diagnostics resume by numbered ACK",()=>Equals(report("Host")["received"],12),
                hostProcess,peerProcess);
            var originalLocal=Exchange.ReadShared(side("Host","p0.out.json"));
            var regressed=(Map)Js.DeserializeObject(U.GetString(originalLocal));
            regressed["beat"]=77;
            Publish(side("Host","p0.out.json"),Exchange.Encode(regressed));
            WaitFor("P0 stale local beat does not overwrite peer input",
                ()=>(int)((Map)report("Host")["control_transport"])["rejected_beats"]>0&&
                originalLocal.SequenceEqual(Exchange.ReadShared(side("Peer","p0.in.json"))),hostProcess,peerProcess);
            Publish(side("Host","p0.out.json"),originalLocal);
            WaitFor("P0 same-identity fresh local snapshot recovers",received,hostProcess,peerProcess);
            Stop("Peer",peerProcess);peerProcess=null;
            output("Host",2,true);
            peerProcess=Call("Peer","run");
            WaitFor("P0 reconnect receives newer frame and a distinct control stream",
                ()=>received()&&(int)((Map)report("Host")["control_transport"])["sessions"]>=2,hostProcess,peerProcess);
            WaitFor("P0 release requested only by Host",received,hostProcess,peerProcess);
            Assert(roles.All(role=>!F.Exists(side(role,"finish"))),"P0 one-sided release must not request sealing");
            output("Peer",4,true);
            WaitFor("P0 different release versions received",received,hostProcess,peerProcess);
            Assert(roles.All(role=>!F.Exists(side(role,"finish"))),"P0 version mismatch must not request sealing");
            var hostRelease=(Map)Js.DeserializeObject(U.GetString(Exchange.ReadShared(side("Host","p0.out.json"))));
            hostRelease["seal"]=false;hostRelease["version"]=4;hostRelease["beat"]=395;
            hostRelease["echo_beat"]=echo("Host");
            Publish(side("Host","p0.out.json"),Exchange.Encode(hostRelease));
            WaitFor("P0 release without a bilateral seal request",()=>received()&&roles.All(role=>
                Equals(report(role)["control_released"],true)&&!F.Exists(side(role,"finish"))),hostProcess,peerProcess);
            hostRelease["seal"]=true;
            hostRelease["beat"]=396;
            var tail=(Map)hostRelease["boundary"];
            tail["tail_turn"]=0;
            Publish(side("Host","p0.out.json"),Exchange.Encode(hostRelease));
            WaitFor("P0 released but no common post-release turn",received,hostProcess,peerProcess);
            Assert(roles.All(role=>!F.Exists(side(role,"finish"))),"P0 bilateral request without tail cannot seal");
            tail["tail_turn"]=19;
            hostRelease["beat"]=397;
            Publish(side("Host","p0.out.json"),Exchange.Encode(hostRelease));
            WaitFor("P0 divergent post-release observations",received,hostProcess,peerProcess);
            Assert(roles.All(role=>!F.Exists(side(role,"finish"))),"P0 divergent tail cannot seal");
            // After reconnect both echoes must advance past the restored high-water marks.
            var peerRelease=(Map)Js.DeserializeObject(U.GetString(Exchange.ReadShared(side("Peer","p0.out.json"))));
            peerRelease["beat"]=401;
            peerRelease["echo_beat"]=echo("Peer");
            Publish(side("Peer","p0.out.json"),Exchange.Encode(peerRelease));
            WaitFor("P0 fresh reciprocal echo while tail still differs",received,hostProcess,peerProcess);
            output("Host",4,true);
            WaitFor("P0 same release and zero mask automatically drain both writers",()=>received()&&
                roles.All(role=>F.Exists(side(role,"finish"))),hostProcess,peerProcess);
            foreach(string role in roles){
                var health=SealHealth(role);
                if(role=="Peer")health["offered"]=health["written"]=health["projected"]=12;
                Publish(side(role,"progress.json"),Exchange.Encode(health));
            }
            WaitFor("P0 two sealed writers and acknowledged segment delivery",()=>roles.All(role=>{
                var resultRow=report(role);
                return Equals(resultRow["sealed_delivery"],true)&&Equals(resultRow["control_released"],true)&&
                    Equals(resultRow["local_capture_status"],"complete")&&Equals(resultRow["remote_capture_status"],"complete")&&
                    Equals(resultRow["transport_complete"],true);
            }),hostProcess,peerProcess);
            Assert(!Equals(report("Host")["classification"],"consistent"),"P0 TLS delivery alone does not certify game execution");
            foreach(string role in roles)F.Delete(side(role,"p0.out.json"));
            WaitFor("P0 empty live frames after exit keep confirmed handback",()=>roles.All(role=>
                Equals(report(role)["p0_local_frame"],false)&&Equals(report(role)["release_confirmed"],true)&&
                Equals(report(role)["control_version"],4)),hostProcess,peerProcess);
            Stop("Host",hostProcess);hostProcess=null;
            hostProcess=Call("Host","run");
            WaitFor("P0 startup restores bilateral release records without a live owner",()=>Equals(report("Host")["release_record_count"],1)&&
                Equals(report("Host")["release_confirmed"],true)&&Equals(report("Host")["p0_local_frame"],false)&&
                Equals(report("Host")["control_version"],4)&&(int)((Map)report("Host")["control_transport"])["sessions"]>=1,hostProcess,peerProcess);
            var copied=LabDir();
            foreach(var file in new[]{"control-v4-local","control-v4-remote"})
                F.Copy(evidence("Host",file),P.Combine(copied,file+".json"));
            F.WriteAllText(P.Combine(copied,"p0-remote.json"),"{",U);
            var damaged=new Exchange(copied,"Host"){Run=Run("Host"),Dir=copied};
            damaged.OuterFailure(new IOException("fixture_owner_exit"));
            var outer=(Map)Js.DeserializeObject(U.GetString(Exchange.ReadShared(P.Combine(copied,"report.json"))));
            Assert(Equals(outer["release_confirmed"],true)&&Equals(outer["control_version"],4)&&
                Equals(outer["sealed_delivery"],false)&&((object[])outer["control_conflicts"]).Length>0,
                "P0 diagnostic failure plus corrupt live snapshot retain immutable release and conflict");
            foreach(string role in roles)output(role,5,false);
            WaitFor("P0 subsequent Hold does not reuse the prior release",()=>received()&&roles.All(role=>
                Equals(report(role)["control_version"],5)&&Equals(report(role)["control_released"],false)&&
                Equals(report(role)["release_record_count"],1)),hostProcess,peerProcess);
            F.Copy(evidence("Host","p0-local"),P.Combine(copied,"p0-local.json"));
            damaged=new Exchange(copied,"Host"){Run=Run("Host"),Dir=copied};
            damaged.OuterFailure(new IOException("fixture_owner_exit"));
            var newer=(Map)Js.DeserializeObject(U.GetString(Exchange.ReadShared(P.Combine(copied,"report.json"))));
            Assert(Equals(newer["release_confirmed"],false)&&Equals(newer["control_version"],5)&&
                Equals(newer["release_record_count"],1),
                "P0 newer Hold wins over prior release even with corrupted remote snapshot");
        }finally{
            try{Stop("Peer",peerProcess);}finally{Stop("Host",hostProcess);}
        }
    }
    static int seq;
    static Exchange.Store Store(string role){
        return new Exchange.Store(P.Combine(Lab,"faults","store"+(++seq)),Run(role));
    }
    static string Grade(Exchange.Store h,Exchange.Store p,int n=1,bool partial=false){
        return (string)Exchange.Compare(h,p,n,partial)["classification"];
    }
    static void Faults(){
        var h=Store("Host");var p=Store("Peer");
        byte[] a=Exchange.Encode(Row("Host")),b=Exchange.Encode(Row("Peer"));
        var row=Row("Peer");h.Append(1,a);
        Assert(p.Append(2,b)=="gap" && Grade(h,p,2)=="missing_evidence","out-of-order and missing segment");
        Assert(p.Append(1,b)=="persisted" && p.Append(1,b)=="duplicate" && p.Count==1,"idempotent storage");
        Reject(()=>p.Append(1,Exchange.Encode(Row("Peer",2))),"segment_conflict");
        Assert(Grade(h,p,2)=="missing_evidence" && Grade(h,p,1,true)=="missing_evidence","tail gap and partial JSONL");
        Assert(Grade(h,p)=="missing_evidence","before alone cannot prove execution");
        foreach(var k in new[]{"role","test_run_id","scenario_id","world_generation","build","protocol","a","b","c"}){
            row=Row("Peer");row[k]="wrong";
            Reject(()=>p.Append(2,Exchange.Encode(row)),"wrong_"+k);
        }
        Reject(()=>p.Append(2,U.GetBytes("{\"a\":0,\"a\":1}")),"duplicate_key");
        Reject(()=>p.Append(2,new byte[16385]),"record_size");
        row=Row("Peer");((Map)row["state"])["private"]="private";
        Reject(()=>p.Append(2,Exchange.Encode(row)),"unknown_state_key");
        h.Append(2,Exchange.Encode(Row("Host",1,"after")));
        p.Append(2,Exchange.Encode(Row("Peer",1,"after")));
        Assert(Grade(h,p,2)=="consistent","per-machine monotonic clocks ignored");
        var info=Row("Peer");info["stage"]="tick";info["operation_id"]=null;info["command_id"]=null;info["world_verified"]=false;
        p.Append(3,Exchange.Encode(info));
        Assert(Grade(h,p,3)=="consistent","diagnostics exclusive of paired boundaries");
        Assert((int)Exchange.Compare(h,p,3,false)["peer_unlinked_diagnostics"]==1,"diagnostics explicitly counted");
        p.Append(4,b);
        Assert(Grade(h,p,4)=="missing_evidence","duplicate before boundary");
        foreach(var k in new[]{"tick","controllers","operation_id","command_id","world_verified","state","game_date"}){
            row=Row("Peer");row[k]=k=="world_verified"?(object)false:null;
            var other=Store("Peer");other.Append(1,Exchange.Encode(row));
            other.Append(2,Exchange.Encode(Row("Peer",1,"after")));
            Assert(Grade(h,other,2)=="missing_evidence","cannot certify missing "+k);
        }
        row=Row("Peer");row["tick"]=0;
        p=Store("Peer");p.Append(1,Exchange.Encode(row));
        p.Append(2,Exchange.Encode(Row("Peer",1,"after")));
        Assert(Grade(h,p,2)=="incomparable","unaligned tick");
        row["tick"]=1;row["operation_id"]="new_operation";
        p=Store("Peer");p.Append(1,Exchange.Encode(row));
        p.Append(2,Exchange.Encode(Row("Peer",1,"after")));
        Assert(Grade(h,p,2)=="missing_evidence","same parameters different operations");
    }
    static Exchange.Store NativeSequence(string role,params int[] serials){
        var store=Store(role);
        bool host=role=="Host";
        foreach(int n in serials)foreach(string stage in host?new[]{"validate","broadcast","before","after"}:new[]{"receive","validate","before","after"}){
            var row=Row(role,n,stage);var s=(Map)row["state"];
            row["operation_id"]="native-5-"+n;row["command_id"]="5-"+n;
            row["world_verified"]=false;
            s["source"]=5;s["sequence"]=n;s["current_serial_known"]=true;
            s["capture_seq"]=store.Count+1;s["clock_source"]="GetTickCount64";
            s["queued_ms"]=host?3:503;s["write_start_ms"]=host?4:504;
            s["member_a"]=5;s["member_b"]=6;s["member_a_tick"]=n;s["member_b_tick"]=n;
            s["native_local_key"]=host?5:6;s["native_role"]=role;
            s["membership_generation"]=1;s["session_epoch"]=host?8:3;s["local_generation"]=host?12:9;
            s["roster_verified"]=true;s["native_session_verified"]=true;s["record_schema"]=2;
            s["ai_flag"]=1;s["district_key"]="district_mining";s["colony_id"]=0;
            if(stage=="validate")s["native_valid"]=true;
            store.Append(store.Count+1,Exchange.Encode(row));
        }
        return store;
    }
    static Map Dim(Exchange.Store h,Exchange.Store p,bool complete=true){
        return Exchange.Dimensions(h,p,complete,Exchange.Compare(h,p,p.Count,!complete));
    }
    static void NativeFaults(){
        var diagnostic=Row("Host",1,"order");
        ((Map)diagnostic["state"])["source"]="observed_queue";
        Assert(Equals(Exchange.Validate(Exchange.Encode(diagnostic),Run("Host"))["stage"],"order"),"order diagnostic retains symbolic source");
        diagnostic["stage"]="before";
        Reject(()=>Exchange.Validate(Exchange.Encode(diagnostic),Run("Host")),"integer_required");
        var h=NativeSequence("Host",1,2);var p=NativeSequence("Peer",1,2);
        var d=Dim(h,p);
        Assert(Equals(d["common_order"],"observed_same_sequence")&&Equals(d["membership"],"matched_native_rows")&&
            Equals(d["control_consistency"],"human_assignments_only")&&Equals(d["observed_result_fields"],"observed_equal"),
            "local generations and native role epochs are machine-specific");
        Assert(Equals(d["logical_world"],"unverified")&&Equals(d["result_consistency"],"unverified")&&
            Equals(d["game_ack_verified"],false)&&Equals(d["hold_verified"],false)&&
            Equals(d["receiver_coverage"],"paired_receipt_observed_all_recipients_unverified"),"no promotion from matched visible evidence");
        foreach(var r in h.Rows.Concat(p.Rows))r["world_verified"]=true;
        Assert(Grade(h,p,8)=="missing_evidence","manual world boolean cannot certify a native record");
        Assert(Equals(Dim(h,p,false)["common_order"],"invalid_window"),"gapped capture invalidates order");
        ((Map)p.Rows[7]["state"])["amount_raw"]="-501";
        Assert(Equals(Dim(h,p)["observed_result_fields"],"observed_difference"),"unaltered provenance with different mineral balance");
        ((Map)p.Rows[7]["controllers"])["c"]="human";
        Assert(Equals(Dim(h,p)["control_consistency"],"different_or_missing"),"native control difference");
        ((Map)p.Rows[7]["state"])["session_epoch"]=4;
        Assert(Equals(Dim(h,p)["membership"],"missing_or_changed"),"local engine session change");
        p=NativeSequence("Peer",2,1);
        Assert(Equals(Dim(h,p)["common_order"],"different"),"same commands reversed on Peer");
        p=NativeSequence("Peer",1,2);p.Rows.RemoveAt(0);
        Assert(Equals(Dim(h,p)["receiver_coverage"],"insufficient"),"missing receive despite execution");
        p=NativeSequence("Peer",1,2);((Map)p.Rows[1]["state"])["native_valid"]=false;
        Assert(Equals(Dim(h,p)["common_order"],"incomparable"),"native rejection cannot certify execution chain");
        p=NativeSequence("Peer",1,2);((Map)p.Rows[0]["state"])["district_key"]="other";
        Assert(Equals(Dim(h,p)["receiver_coverage"],"insufficient"),"changed payload between receive and execution");
        p=NativeSequence("Peer",1,2);((Map)p.Rows[3]["state"])["sequence"]=77;
        Assert(Equals(Dim(h,p)["command_correlation"],"insufficient"),"serial disagreement with command id");
        p=NativeSequence("Peer",1,2);p.Rows.Reverse(2,2);
        Assert(Equals(Dim(h,p)["command_correlation"],"insufficient"),"execute after preceding before refused");
        var health=new Map{{"capacity",2048},{"offered",8},{"queued",0},{"inflight",0},{"peak",8},{"written",8},
            {"projected",8},{"dropped",0},{"write_failed",0},{"first_gap",0},{"last_gap",0},{"gap",false},
            {"timed_out",false},{"closed",true},{"complete",true},{"pid",123},{"last_write_ms",9},{"clock","GetTickCount64"}};
        Assert(Exchange.Healthy(Exchange.CheckHealth(health),h),"complete native writer status");
        ((Map)h.Rows[4]["state"])["capture_seq"]=4;
        Assert(!Exchange.Healthy(Exchange.CheckHealth(health),h),"duplicate capture sequence invalidates a closed run");
        ((Map)h.Rows[4]["state"])["capture_seq"]=5;
        ((Map)h.Rows[5]["state"])["write_start_ms"]=1;
        Assert(!Exchange.Healthy(Exchange.CheckHealth(health),h),"write preceding enqueue invalidates a closed run");
        ((Map)h.Rows[5]["state"])["write_start_ms"]=4;
        health["timed_out"]=true;
        Assert(!Exchange.Healthy(Exchange.CheckHealth(health),h),"tail timeout with all bytes present");
        health["offered"]=10;
        Reject(()=>Exchange.CheckHealth(health),"capture_accounting");
        health["dropped"]=2;health["gap"]=true;health["timed_out"]=false;
        Assert(!Exchange.Healthy(Exchange.CheckHealth(health),h),"full queue gap invalidates capture");
        health["dropped"]=0;health["write_failed"]=2;
        Assert(!Exchange.Healthy(Exchange.CheckHealth(health),h),"writer failure invalidates capture");
    }
    static Map SealHealth(string role){
        return new Map{{"capacity",2048},{"offered",4},{"queued",0},{"inflight",0},{"peak",4},{"written",4},
            {"projected",4},{"dropped",0},{"write_failed",0},{"first_gap",0},{"last_gap",0},{"gap",false},
            {"timed_out",false},{"closed",true},{"complete",true},{"pid",role=="Host"?123:456},{"last_write_ms",600},{"clock","GetTickCount64"}};
    }
    static string LabDir(){
        var dir=P.Combine(Lab,"seal-"+(++seq));D.CreateDirectory(dir);return dir;
    }
    static Exchange Sealed(string dir,bool create=true){
        var app=new Exchange(dir,"Host"){Run=Run("Host"),Dir=dir};
        if(create){
            F.WriteAllBytes(P.Combine(dir,"run.json"),Exchange.Encode(app.Run));
            foreach(string role in new[]{"Host","Peer"}){
                var rows=NativeSequence(role,1);
                var store=new Exchange.Store(P.Combine(dir,role=="Host"?"local":"received"),Run(role));
                for(int n=1;n<=rows.Count;n++)store.Append(n,rows.Get(n));
                F.WriteAllBytes(P.Combine(dir,role=="Host"?"capture.json":"remote-capture.json"),Exchange.Encode(SealHealth(role)));
            }
            F.WriteAllBytes(P.Combine(dir,"transfer.json"),Exchange.Encode(new{advertised=4,received=4,complete=true,gaps=0,duplicates=0}));
        }
        app.Source=new Exchange.Capture(null,new Exchange.Store(P.Combine(dir,"local"),app.Run));
        app.Restore(dir);
        return app;
    }
    static void SealTests(){
        var dir=LabDir();var a=Sealed(dir);
        var r=a.Report(null,"peer_disconnected");
        Assert(Equals(r["classification"],"missing_evidence")&&Equals(r["sealed_delivery"],true)&&
            Equals(r["connection"],"peer_disconnected")&&Equals(r["paired"],0),"sealed timeout retains native grade");
        Assert(Equals(r["field_status"],"sealed_with_gaps")&&
            Equals(((Map)Js.DeserializeObject(F.ReadAllText(P.Combine(dir,"field-check.json"))))["sealed_delivery"],true)&&
            F.ReadAllText(P.Combine(dir,"field-check.txt")).Contains("主机配对读取"),"field report retains sealed delivery with missing diagnostics");
        var old=F.ReadAllBytes(P.Combine(dir,"report.json"));
        a.OuterFailure(new IOException("network"));
        Assert(old.SequenceEqual(F.ReadAllBytes(P.Combine(dir,"report.json"))),"outer failure keeps sealed report");
        var b=Sealed(dir,false);
        Assert(Equals(b.Report(null,"waiting_for_peer")["sealed_delivery"],true),"restore complete without peer");
        string output=P.Combine(Lab,"offline");
        var rr=Exchange.Recompare(dir,output);
        Assert(Equals(rr["classification"],"missing_evidence")&&Equals(rr["sealed_delivery"],true)&&
            Equals(((Map)rr["dimensions"])["command_correlation"],"matched_native_source_serial")&&
            Equals(((Map)rr["dimensions"])["logical_world"],"unverified"),"offline reader applies production comparison");
        Reject(()=>Exchange.Recompare(dir,output),"use_new_separate_output");
        Reject(()=>Exchange.Recompare(dir,P.Combine(dir,"new")),"use_new_separate_output");
        b.RemoteHealth["complete"]=false;b.RemoteHealth["closed"]=false;
        Assert(Equals(b.Report(null,"peer_disconnected")["reason"],"peer_disconnected"),"disconnect before peer seal invalid");
        b.RemoteHealth=SealHealth("Peer");b.RemoteHealth["write_failed"]=1;b.RemoteHealth["written"]=3;
        Assert(Equals(b.Report(null,"peer_disconnected")["reason"],"capture_incomplete"),"damaged capture overrides old grade");
        b.RemoteHealth=SealHealth("Peer");
        Assert(b.Peer.Append(1,b.Peer.Get(1))=="duplicate"&&Equals(b.Report(null)["sealed_delivery"],true),"same segment repeated after seal");
        Reject(()=>b.Peer.Append(1,b.Peer.Get(2)),"segment_conflict");
        b.Conflict=true;
        Assert(Equals(b.Report(null,"peer_disconnected")["reason"],"segment_conflict"),"conflict invalid despite old receipt");
        dir=LabDir();a=Sealed(dir);
        F.Delete(Exchange.Chunk(P.Combine(dir,"received"),2));
        rr=Exchange.Recompare(dir,P.Combine(Lab,"missing"));
        Assert(Equals(rr["classification"],"collection_or_transfer_failure")&&Equals(rr["sealed_delivery"],false)&&
            Equals(((Map)rr["dimensions"])["transport_integrity"],"incomplete"),"missing after seal blocks replay");
        dir=LabDir();a=Sealed(dir);
        F.WriteAllText(Exchange.Chunk(P.Combine(dir,"received"),2),"{}",U);
        Reject(()=>Exchange.Recompare(dir,P.Combine(Lab,"bad-input")),"wrong_fields");
        dir=LabDir();a=Sealed(dir);
        D.CreateDirectory(a.Plugin);
        a.LocalHealth["complete"]=false;a.LocalHealth["closed"]=false;
        a.RequestDrain(100);
        a.RequestDrain(200);
        a.CheckDrain(100+Exchange.DrainLimitMs-1);
        Reject(()=>a.CheckDrain(100+Exchange.DrainLimitMs),"seal_timeout");
        Assert(Equals(a.Report(null)["reason"],"seal_timeout"),"F drain deadline cannot be extended by repeated key");
        Assert(Equals(Sealed(dir,false).Report(null)["reason"],"seal_timeout"),"F timeout survives restart");
        dir=LabDir();a=Sealed(dir);
        D.CreateDirectory(a.Plugin);
        a.LocalHealth=null;a.RequestDrain(1);a.LocalHealth=SealHealth("Host");a.CheckDrain(100);
        Assert(Equals(a.Report(null)["sealed_delivery"],true),"F successful drain");
    }
    static Map ExtendedProgress(){
        var h=SealHealth("Host");
        h["publish_failures"]=1;h["first_publish_step"]="replace";h["first_publish_win32"]=32;
        h["first_publish_ms"]=200;h["publish_recovered"]=true;h["publish_pending"]=false;
        h["last_publish_ms"]=700;h["first_error"]="";h["first_error_ms"]=0;h["first_win32"]=0;
        return h;
    }
    static void FieldFixFiles(){
        string dir=LabDir(),file=P.Combine(dir,"capture.progress.json");
        var original=Exchange.Encode(SealHealth("Host"));var updated=Exchange.Encode(ExtendedProgress());
        Exchange.Save(file,original);
        using(var reader=Exchange.OpenShared(file)){
            Exchange.Save(file,updated);
            Assert(Exchange.ReadShared(file).SequenceEqual(updated)&&reader.Length==original.Length,
                "production Exchange shared reader allows atomic replacement and retains original view");
        }
        int code=0;
        using(F.Open(file,FileMode.Open,FileAccess.Read,FileShare.ReadWrite)){
            try{Exchange.Save(file,original);}
            catch(IOException e){code=e.HResult&65535;}
            catch(UnauthorizedAccessException e){code=e.HResult&65535;}
            Assert((code==5||code==32||code==33)&&Exchange.ReadShared(file).SequenceEqual(updated),
                "non-deleting reader blocks replacement Win32="+code);
        }
        Exchange.Save(file,original);
        Assert(Exchange.ReadShared(file).SequenceEqual(original)&&!D.GetFiles(dir,"*.pending").Any(),
            "replacement after unlock leaves no stranded temporary files");
        dir=LabDir();var app=Sealed(dir);D.CreateDirectory(app.Plugin);
        file=P.Combine(app.Plugin,"m56-"+app.Run["test_run_id"]+".progress.json");
        string raw=P.Combine(dir,"capture-input.jsonl");
        var source=app.Source.Local;
        F.WriteAllLines(raw,source.Rows.Select(row=>Js.Serialize(row)),U);
        app.Source=new Exchange.Capture(raw,source);
        app.LocalHealth=null;
        app.RequestDrain(0);
        var h=ExtendedProgress();
        Assert(Exchange.Healthy(Exchange.CheckHealth(h),source),"recovered progress conflict is not a capture gap");
        h["complete"]=false;h["closed"]=false;
        Exchange.Save(file,Exchange.Encode(h));app.PollHealth();
        h["closed"]=true;h["publish_recovered"]=false;h["publish_pending"]=true;
        h["first_error"]="progress_unavailable";h["first_error_ms"]=300;h["first_win32"]=32;
        Exchange.Save(P.ChangeExtension(file,"error.json"),Exchange.Encode(h));
        app.PollHealth();app.CheckDrain(25);app.CheckDrain(Exchange.DrainLimitMs+1);
        var r=app.Report(null);
        Assert(Equals(r["first_error"],"progress_unavailable")&&Equals(r["drain"],"incomplete")&&
            Equals(r["transport_complete"],true)&&Equals(r["sealed_delivery"],false)&&Equals(r["local_segments"],4),
            "terminal publication failure overrides stale progress, retains rows and ends drain without extra timeout");
        Assert(Equals(Sealed(dir,false).Report(null)["first_error"],"progress_unavailable"),"terminal failure survives restart");
        dir=LabDir();app=Sealed(dir);D.CreateDirectory(app.Plugin);
        h=ExtendedProgress();h["complete"]=h["closed"]=false;h["gap"]=true;h["offered"]=5;h["write_failed"]=1;
        h["first_error"]="write_failed";h["first_error_ms"]=222;h["first_win32"]=112;
        app.LocalHealth=Exchange.CheckHealth(h);
        app.RequestDrain(0);app.CheckDrain(100);
        Reject(()=>app.CheckDrain(Exchange.DrainLimitMs),"seal_timeout");
        app.RemoteError=true;
        r=app.Report(null);
        Assert(Equals(r["first_error"],"write_failed")&&((string[])r["errors"]).Contains("seal_timeout")&&
            ((string[])r["errors"]).Contains("peer_capture_error")&&Equals(r["drain"],"timed_out")&&
            Equals(r["transport_complete"],true)&&Equals(r["sealed_delivery"],false),
            "write failure retained before later timeout and remote failure");
        dir=LabDir();app=Sealed(dir);
        app.Advertised=5;app.RemoteHealth["offered"]=app.RemoteHealth["written"]=app.RemoteHealth["projected"]=5;
        r=app.Report(null);
        Assert(Equals(r["remote_capture_status"],"draining")&&Equals(r["sealed_delivery"],false)&&
            Equals(r["transport_complete"],false)&&r["first_error"]==null,"pending remote numbered tail remains eligible for transfer");
        dir=LabDir();app=Sealed(dir);
        string connection=P.Combine(dir,"connection.json");
        app.Report(null);
        using(F.Open(connection,FileMode.Open,FileAccess.Read,FileShare.ReadWrite)){
            Assert(Equals(app.Report(null)["sealed_delivery"],true),"connection file lock cannot stop the capture process");
        }
        app.Report(null);
        string io=Js.Serialize(app.Report(null)["snapshot_io"]);
        Assert(io.Contains("connection")&&io.Contains("\"recovered\":true"),"connection publication failure and recovery reported separately");
    }
    static void PayloadTests(){
        foreach(var type in new[]{"district","replace_district","zone","upgrade_building","replace_building","repair_building","clear_deposit_blocker","army","military_ship","colony_ship"}){
            var h=NativeSequence("Host",1);var p=NativeSequence("Peer",1);
            bool ship=type.EndsWith("_ship");
            foreach(var r in h.Rows.Concat(p.Rows)){
                var state=(Map)r["state"];
                state["qualification_state"]="active";state["record_schema"]=3;state["build_type"]=type;
                if(type!="district")state.Remove("district_key");
                switch(type){
                    case "district":state["build_key"]=state["district_key"];break;
                    case "replace_district":state["build_key"]="district_mining";state["previous_district_key"]="district_farming";break;
                    case "zone":state["build_key"]="zone_foundry";state["district_id"]=1;state["zone_slot_id"]=0x81000042L;break;
                    case "clear_deposit_blocker":state["deposit_id"]=0;break;
                    case "repair_building":case "replace_building":
                    case "upgrade_building":state["build_key"]="lab";state["building_id"]=1;state["zone_id"]=0;break;
                    case "army":state["build_key"]="army";state["species_id"]=0;break;
                    default:
                        r["command_id"]=r["operation_id"]=null;
                        state.Remove("country_id");state.Remove("colony_id");state.Remove("planet_id");
                        state["diagnostic_only"]=true;state["scope_country"]=2;state["starbase_id"]=0;state["design_id"]=7;
                        if(type=="colony_ship")state["species_id"]=0;
                        break;
                }
                Exchange.Validate(Exchange.Encode(r),Run((string)r["role"]));
            }
            var d=Dim(h,p);var changed=(Map)p.Rows[0]["state"];
            if(ship){
                Assert(Equals(((Map)d["ship_diagnostics"])["matched_payload_chains"],1)&&
                    Equals(d["command_correlation"],"insufficient")&&Grade(h,p,4)=="missing_evidence",type+" diagnostic chain excluded from C");
                changed[type=="colony_ship"?"species_id":"design_id"]=55;
                Assert(Equals(((Map)Dim(h,p)["ship_diagnostics"])["unresolved"],1),type+" payload changed in receive");
                changed[type=="colony_ship"?"species_id":"design_id"]=type=="colony_ship"?0:7;
                foreach(var row in h.Rows.Concat(p.Rows))((Map)row["state"]).Remove("starbase_id");
                Assert(Equals(((Map)Dim(h,p)["ship_diagnostics"])["matched_payload_chains"],0),type+" missing starbase");
            }else{
                Assert(Equals(d["common_order"],"observed_same_sequence")&&Grade(h,p,4)=="missing_evidence",type+" payload across phases without world promotion");
                string field=type=="army"?"species_id":type=="district"?"build_key":type=="replace_district"?"previous_district_key":type=="zone"?"zone_slot_id":type.EndsWith("_building")?"building_id":"deposit_id";
                changed.Remove(field);
                Assert(Equals(Dim(h,p)["peer_receive_validation"],false),type+" missing field at receive");
                foreach(var row in p.Rows)((Map)row["state"])[field]=(type=="district"||type=="replace_district")?(object)"other":55;
                Assert(Equals(Dim(h,p)["receiver_coverage"],"insufficient"),type+" mismatched receiver target");
            }
        }
    }
    static void ScopeTests(){
        var h=NativeSequence("Host",1);var p=NativeSequence("Peer",1);
        foreach(var r in h.Rows.Concat(p.Rows)){
            var state=(Map)r["state"];
            state["qualification_state"]="active";state["record_schema"]=3;
            state.Remove("district_key");state["build_key"]="building_research_lab_1";
            state["build_type"]="building";state["zone_id"]=0;
            Exchange.Validate(Exchange.Encode(r),Run((string)r["role"]));
        }
        var prep=Row("Host",1,"qualification");var s=(Map)prep["state"];
        prep["session_id"]="setup";prep["world_verified"]=false;prep["operation_id"]=prep["command_id"]=null;
        s["record_schema"]=3;s["qualification_state"]="preparing";s["member_a"]=44;s["session_epoch"]=1;s["local_generation"]=1;
        h.Rows.Insert(0,Exchange.Validate(Exchange.Encode(prep),Run("Host")));
        var d=Dim(h,p);
        Assert(Equals(d["common_order"],"observed_same_sequence")&&Equals(d["membership"],"matched_native_rows"),"setup rows retained outside active roster window");
        var foreign=Row("Host",1,"after");var fs=(Map)foreign["state"];
        fs.Remove("country_id");fs["scope_country"]=29;fs["diagnostic_only"]=true;
        Reject(()=>Exchange.Validate(Exchange.Encode(foreign),Run("Host")),"diagnostic_command_identity");
        foreign["command_id"]=foreign["operation_id"]=null;
        h.Rows.Add(Exchange.Validate(Exchange.Encode(foreign),Run("Host")));
        d=Dim(h,p);
        Assert(Equals(d["common_order"],"observed_same_sequence")&&Equals(d["host_diagnostic_only"],1),"non C readback cannot satisfy or invalidate C boundaries");
        ((Map)p.Rows[2]["state"])["zone_id"]=1;
        Assert(Equals(Dim(h,p)["receiver_coverage"],"insufficient"),"building carrier disagreement");
        var x=Store("Host");var y=Store("Peer");
        foreach(int n in new[]{100,101,102}){
            foreach(string role in new[]{"Host","Peer"}){
                var side=role=="Host"?x:y;
                foreach(string stage in new[]{role=="Host"?"broadcast":"receive","execute_before","execute_after"}){
                    var row=Row(role,n,"command_category");
                    row["operation_id"]=row["command_id"]=null;row["world_verified"]=false;
                    var md=new Map{{"record_schema",3},{"category","select_event_option"},{"observed_stage",stage},
                        {"origin","transport_header"},{"current_serial_known",true},{"source",0},{"sequence",n},
                        {"event_instance_id",77},{"event_definition",9},{"option_index",0},{"ai_flag",0}};
                    if(stage=="execute_after")md["history_option"]=0;
                    row["state"]=md;
                    side.Append(side.Count+1,Exchange.Encode(row));
                }
            }
        }
        var diag=(Map)Dim(x,y)["category_diagnostics"];
        Assert(Equals(diag["matched_transport_headers"],3)&&Equals(diag["visible_readbacks"],3)&&
            Grade(x,y,9)=="missing_evidence","repeated event headers distinguished without command promotion");
        y.Append(y.Count+1,y.Get(1));
        ((Map)y.Rows[4]["state"])["event_instance_id"]=78;
        diag=(Map)Dim(x,y)["category_diagnostics"];
        Assert(Equals(diag["ambiguous"],2)&&Equals(diag["visible_readbacks"],1),"duplicate or changed targets remain ambiguous");
        var stub=Row("Peer",1,"command_category");stub["state"]=new Map{{"origin","vtable_only"}};
        Reject(()=>Exchange.Validate(Exchange.Encode(stub),Run("Peer")),"diagnostic_command_identity");
    }
    static void ProgressCases(){
        // Keep the native metadata separate from transfer serials. These are
        // simulated inputs to the same live review used by the console.
        var l=Scene("Host");var r=Scene("Peer");
        foreach(var side in new[]{l,r}){
            foreach(var row in side.Rows){
                if(Equals(row["stage"],"session_diagnostic")||Equals(row["stage"],"observer_stats")||
                   Equals(row["stage"],"tick"))continue;
                var s=(Map)row["state"];
                s["member_b_tick"]=(int)s["member_a_tick"]-1;row["tick"]=null;
                if(s.ContainsKey("build_key")){s["queue_id"]=2;s["alloys_raw"]="8000";}
                if(s.ContainsKey("observed_stage")&&Equals(s["observed_stage"],"execute_before")){
                    s["order_count"]=0;s["reason"]="no_current_order";
                }
            }
        }
        var waiting=Review(l,r);
        Assert(Equals(((Map)waiting["serial_observations"])["fleet_moves"],0)&&
            ((string)waiting["action"]).Contains("不要重复操作"),"no bracket no match, no repeated UI request");
        Push(l,FieldRow("Host","tick",16));Push(r,FieldRow("Peer","tick",16));
        var checkedRows=Review(l,r);
        var serial=(Map)checkedRows["serial_observations"];
        Assert(Equals(serial["fleet_moves"],2)&&Equals(serial["labs"],1)&&Equals(serial["common_execution_tick_verified"],false)&&
            Equals(checkedRows["requested_actions_observed"],false)&&Equals(checkedRows["diagnostic_targets_observed"],false)&&
            Equals(checkedRows["status"],"action_incomplete")&&Equals(checkedRows["recommend_seal"],true)&&
            ((string)checkedRows["action"]).Contains("不要重做"),"paired member progress records human evidence but never a common tick");
        var failed=Review(l,r,false,true);
        Assert(Equals(((Map)failed["serial_observations"])["labs"],0)&&Equals(failed["status"],"failed"),"capture fault removes serial credit");
        var disconnected=Exchange.Review(Run("Host"),new Exchange.FieldSamples(l,r,true),false,false,false,true,false,false,false,l.Count,r.Count,r.Count,true);
        Assert(Equals(((Map)disconnected["serial_observations"])["fleet_moves"],0)&&
            Equals(disconnected["recommend_seal"],false),"live disconnect prevents advisory completion");
        ((Map)r.Rows.Last()["state"])["read_revoked"]=true;
        Assert(Equals(((Map)Review(l,r)["serial_observations"])["fleet_moves"],0),"revoked frame cannot confirm prior progress");
    }
    static void FieldPairs(){
        var code=Finish(Call("Host","pair-field")).Trim().Split('\n').Last().Trim();
        Finish(Call("Peer","pair-field",code+"\n"));
        var h=Run("Host");var p=Run("Peer");
        Assert(Equals(h["scenario_id"],"S1")&&Equals(h["a"],0)&&Equals(h["b"],1)&&Equals(h["c"],2)&&
            Equals(h["role"],"Host")&&Equals(p["role"],"Peer")&&Equals(h["build"],Exchange.Build)&&
            (h["test_run_id"] as string).StartsWith("r")&&h.Where(k=>k.Key!="role").All(k=>Equals(k.Value,p[k.Key]))&&
            !h.ContainsKey("token")&&!h.ContainsKey("key"),"one code field pairing via production executable, no manual IDs or secrets in run metadata");
        ProgressCases();
        string id=(string)h["test_run_id"];
        var states=new Dictionary<string,Map>();
        foreach(string role in new[]{"Host","Peer"}){
            var data=Scene(role);
            if(role=="Host")Push(data,Probe());
            var health=SealHealth(role);
            health["offered"]=health["written"]=health["projected"]=data.Count;
            health["closed"]=health["complete"]=false;
            states[P.Combine(Plugin(role),"m56-"+id+".progress.json")]=health;
            var jsonl=String.Concat(data.Rows.Select(r=>Js.Serialize(r)+"\n"));
            F.WriteAllText(P.Combine(Plugin(role),"m56-"+id+".jsonl"),jsonl,U);
            F.WriteAllText(P.Combine(Lab,role+"-field.fixture.jsonl"),jsonl,U);
        }
        foreach(var f in states)F.WriteAllBytes(f.Key,Exchange.Encode(f.Value));
        string dir=P.Combine(Root("Host"),"M56-evidence",id,"Host");
        Func<string> fieldStatus=()=>Convert.ToString(((Map)Js.DeserializeObject(U.GetString(Exchange.ReadShared(P.Combine(dir,"field-check.json")))))["status"]);
        Process host=null,peer=null;
        try{
            host=Call("Host","run");peer=Call("Peer","run");
            WaitFor("live two EXE diagnostic checklist over TLS",()=>fieldStatus()=="ready_to_seal",host,peer);
            F.Copy(P.Combine(dir,"field-check.json"),P.Combine(Lab,"field-live.json"));
            foreach(var f in states){
                f.Value["closed"]=f.Value["complete"]=true;
                F.WriteAllBytes(f.Key+".new",Exchange.Encode(f.Value));F.Replace(f.Key+".new",f.Key,null);
            }
            WaitFor("both sealed checklist over TLS",()=>fieldStatus()=="sealed_diagnostics",host,peer);
            foreach(string name in new[]{"field-check.json","field-check.txt"})
                F.Copy(P.Combine(dir,name),P.Combine(Lab,name));
        }finally{
            try{Stop("Peer",peer);}finally{Stop("Host",host);}
        }
    }
    static Map FieldRow(string role,string stage,int n){
        var r=Row(role,n,stage);
        r["operation_id"]=r["command_id"]=null;r["world_verified"]=false;
        r["state"]=new Map{{"member_a",5},{"member_b",6},{"member_a_tick",n},{"member_b_tick",n},
            {"native_session_verified",true},{"roster_verified",true},{"native_local_key",role=="Host"?5:6},{"native_role",role},
            {"local_generation",role=="Host"?2:1},{"membership_generation",1},{"session_epoch",1},{"record_schema",3},
            {"read_revoked",false},{"qualification_state","active"}};
        return r;
    }
    static void Push(Exchange.Store store,Map row){
        var s=(Map)row["state"];
        s["capture_seq"]=store.Count+1;s["queued_ms"]=s["write_start_ms"]=550+store.Count;
        s["clock_source"]="GetTickCount64";
        store.Append(store.Count+1,Exchange.Encode(row));
    }
    static Exchange.Store Scene(string role){
        var store=Store(role);
        bool host=role=="Host";
        var d=FieldRow(role,"session_diagnostic",1);
        var state=(Map)d["state"];state["install_state"]="create_failed";state["callback_count"]=0;
        state["inspect_success"]=0;state["inspect_reason"]="none";state["session_source"]="CSession_Dispatch";
        state["dispatch_install"]="enabled";state["dispatch_profile"]="matched";state["dispatch_reason"]="none";
        state["dispatch_callbacks"]=state["dispatch_success"]=1;state["dispatch_last_ms"]=500;
        Push(store,d);
        Push(store,FieldRow(role,"tick",1));
        var stats=FieldRow(role,"observer_stats",1);((Map)stats["state"])["peer_post_hook"]=!host;Push(store,stats);
        foreach(int n in new[]{11,12,13}){
            bool move=n<13;
            var phases=move?new[]{host?"broadcast":"receive","execute_before","execute_after"}:
                host?new[]{"validate","broadcast","before","after"}:new[]{"receive","validate","before","after"};
            foreach(string stage in (host?phases:new[]{"ui_post"}.Concat(phases).ToArray())){
                bool post=stage=="ui_post";
                var row=FieldRow(role,move?"command_category":stage,n);
                var s=(Map)row["state"];
                s["source"]=6;s["current_serial_known"]=!post;s["scope_country"]=1;s["ai_flag"]=0;
                if(post){s["source_verified"]=true;s["origin"]="ui_post";}
                else s["sequence"]=n;
                if(move){
                    s["category"]="fleet_send_to_location";s["observed_stage"]=stage;
                    if(!post)s["origin"]="transport_header";
                    s["fleet_id"]=6;s["system_id"]=108;
                    if(stage=="execute_after"){
                        s["native_order_id"]=n;s["observed_system_id"]=108;s["order_count"]=1;
                    }
                }else{
                    s["build_type"]="building";s["build_key"]="building_research_lab_1";
                    s["diagnostic_only"]=true;s["colony_id"]=1;s["zone_id"]=47;s["queue_id"]=3;
                    if(stage=="validate")s["native_valid"]=true;
                    if(stage=="before"||stage=="after"){
                        s["planet_id"]=22;s["order_count"]=stage=="after"?1:0;s["event"]="execute";
                        s["amount_raw"]=stage=="after"?"1000":"1400";
                        if(stage=="after")s["queue_item_id"]=9;
                    }
                }
                Push(store,row);
            }
        }
        return store;
    }
    static Map Review(Exchange.Store h,Exchange.Store p,bool complete=false,bool failed=false){
        return Exchange.Review(Run("Host"),new Exchange.FieldSamples(h,p,true),false,complete,true,true,complete,
            false,failed,h.Count,p.Count,p.Count,true);
    }
    static Map Probe(){
        var probe=FieldRow("Host","paired_probe",13);probe["tick"]=null;
        var ps=(Map)probe["state"];ps["method"]="get_status";ps["status"]="ok";ps["readback_confirmed"]=true;
        ps["country_id"]=2;
        return probe;
    }
    static void FieldCases(){
        var h=Scene("Host");var p=Scene("Peer");
        var check=Review(h,p);
        var counts=(Map)check["counts"];
        Assert(((string)check["action"]).Contains("现场检查")&&((string)check["action"]).Contains("不要按 F"),
            "check the live sample before advising a seal");
        var startup=Exchange.Review(Run("Host"),new Exchange.FieldSamples(h,p,true),false,false,true,true,false,false,false,0,0,0,false);
        Assert(((string)startup["action"]).Contains("现在可以启动群星了")&&
            Exchange.PeerHint(false,null,null,false,false,0).Contains("已连接")&&
            !Exchange.PeerHint(false,"waiting","waiting",false,false,0).Contains("已连接")&&
            !Exchange.PeerHint(false,"bad",null,false,false,0).Contains("已连接"),"start advice requires connected exchange");
        Assert(Exchange.PeerHint(true,null,"peer_disconnected",true,false,20).Contains("回传完成")&&
            !Exchange.PeerHint(false,null,null,true,true,20).Contains("回传完成"),"Peer separates drain and sealed acknowledgement");
        Assert(Equals(check["status"],"ready_to_seal")&&Equals(check["recommend_seal"],true)&&
            Equals(counts["same_b_fleet_moves"],2)&&Equals(counts["peer_builds"],1)&&Equals(counts["c_natural_builds"],0),
            "dispatch path plus two same fleet native serials and Earth lab qualify for diagnostic sealing only");
        Assert(Equals(counts["peer_ui_posts"],3)&&Equals(counts["peer_ui_moves"],2)&&Equals(counts["peer_ui_builds"],1)&&
            Equals(counts["category_without_header"],0)&&Equals(counts["peer_post_hook"],true)&&Equals(check["origin_to_serial_verified"],false),
            "pre-serial Peer UI source observed independently of transport identities");
        Assert(Equals(check["mp_supported"],false)&&Equals(check["live_verified"],false)&&
            ((List<Map>)check["issues"]).Count(i=>Equals(i["state"],"development_required"))==4&&
            Grade(h,p,p.Count)=="missing_evidence","diagnostic checklist never promotes missing world grant ACK or control");
        Assert(Equals(Review(h,p,true)["status"],"sealed_with_gaps")&&Equals(check["requested_actions_observed"],true)&&
            Equals(check["diagnostic_targets_observed"],false)&&
            Equals(Review(h,p,false,true)["status"],"failed")&&Equals(Review(h,p,false,true)["diagnostic_targets_observed"],false),
            "field classification separates seal from capture failure");
        Push(h,Probe());
        Assert(Equals(counts["host_paired_read"],false)&&new Exchange.FieldSamples(h,p,true).HostProbe,
            "paired read conditions and actual current route receipt are independent");
        ((Map)h.Rows.Last()["state"])["country_id"]=1;
        Assert(!new Exchange.FieldSamples(h,p,true).HostProbe,"foreign read receipt is not an authorized target probe");
        var fast=Scene("Host");((Map)fast.Rows.First()["state"])["dispatch_reason"]="loading";
        for(int i=2;i<=8;i++)Push(fast,FieldRow("Host","tick",i));
        Assert(!new Exchange.SideCheck(fast).NoProgress,"fast startup turns wait for a full diagnostic refresh");
        fast.Rows.Last()["monotonic_ms"]=6010;
        Assert(new Exchange.SideCheck(fast).NoProgress,"stalled session after diagnostics gives bounded stop hint");
        var x=Scene("Host");var y=Scene("Peer");
        foreach(string role in new[]{"Host","Peer"}){
            foreach(int n in new[]{14,15}){
                var row=FieldRow(role,"command_category",n);
                var s=(Map)row["state"];
                s["observed_stage"]=role=="Host"?"broadcast":"receive";s["scope_country"]=1;
                s["current_serial_known"]=true;s["source"]=6;s["sequence"]=n;s["ai_flag"]=0;s["origin"]="transport_header";
                if(n==14){s["category"]="move_army_to_orbit_command";s["army_count"]=1;s["army_retreat"]=false;s["army_id"]=7;}
                else{s["category"]="create_or_update_ship_design";s["design_id"]=42;s["design_stage_count"]=3;}
                Push(role=="Host"?x:y,row);
            }
        }
        var more=new Exchange.FieldSamples(x,y,true);
        Assert(more.ArmyHeaders==1&&more.DesignHeaders==1&&more.Moves==2&&more.PeerLabs==1&&
            Equals(((Map)Dim(x,y)["category_diagnostics"])["visible_readbacks"],2),"army or design headers are not execution readbacks");
        var app=new Exchange(LabDir(),"Host");
        Assert(!app.ConfirmSeal(0,false)&&!app.ConfirmSeal(100,false)&&app.ConfirmSeal(500,false)&&
            !app.ConfirmSeal(1200,false)&&!app.ConfirmSeal(9700,false)&&app.ConfirmSeal(9800,true),
            "incomplete and expired F require deliberate confirmation, recommendation allows immediate seal");
        var byState=p.Rows.Select(r=>(Map)r["state"]).ToList();
        var diag=byState.First();diag["dispatch_callbacks"]=diag["dispatch_success"]=0;
        Assert(Equals(Review(h,p)["status"],"session_incomplete"),"zero callbacks do not confirm a session");
        diag["dispatch_callbacks"]=diag["dispatch_success"]=1;diag["dispatch_reason"]="state";
        Assert(Equals(Review(h,p)["status"],"session_incomplete"),"latest rejected inspection outranks old success");
        diag["dispatch_reason"]="none";
        var last=byState.Last();last["read_revoked"]=true;
        Assert(Equals(Review(h,p)["can_continue"],false)&&Equals(Review(h,p)["recommend_seal"],true),
            "revoked session cannot continue stale authority");
        last["read_revoked"]=false;
        var m=byState.Where(s=>s.ContainsKey("sequence")&&Equals(s["sequence"],12)).ToList();
        foreach(var a in m)a["sequence"]=11;
        Assert(new Exchange.FieldSamples(h,p,true).Moves==0,"reused transport serial never credits duplicate movement");
        foreach(var a in m)a["sequence"]=12;
        m.Last()["native_order_id"]="not_native";
        Assert(new Exchange.FieldSamples(h,p,true).Moves==1,"missing order witness leaves only one movement");
        m.Last()["native_order_id"]=12;
        m.First().Remove("scope_country");
        Assert(new Exchange.FieldSamples(h,p,true).UnattributedMoves==1&&Equals(Review(h,p)["status"],"action_needed"),
            "unknown fleet controller cannot certify B");
        m.First()["scope_country"]=1;
        var all=h.Rows.Concat(p.Rows).Select(r=>(Map)r["state"]).ToList();
        foreach(var s in all.Where(s=>s.ContainsKey("build_key")))s["zone_id"]=48;
        Assert(new Exchange.FieldSamples(h,p,true).OtherBuilds==1&&new Exchange.FieldSamples(h,p,true).PeerLabs==0,
            "alternate zone captured separately from fixed lab");
        foreach(var s in all.Where(s=>s.ContainsKey("fleet_id")))s["fleet_id"]=8;
        Assert(new Exchange.FieldSamples(h,p,true).OtherMoves==2&&new Exchange.FieldSamples(h,p,true).Moves==0,
            "other fleet cannot replace scenario fleet");
        last["queue_item_id"]=19;
        Assert(Equals(Review(h,p)["status"],"action_incomplete")&&Equals(Review(h,p)["recommend_seal"],true),
            "queue disagreement calls for preserved evidence instead of duplicate order");
    }
    static int Main(string[] args){
        try{
            // .NET Framework uses Console.InputEncoding for Process.StandardInput.
            // On UTF-8 consoles its BOM would prefix the first prompt answer.
            if(Console.InputEncoding.CodePage==U.CodePage)Console.InputEncoding=U;
            Console.WriteLine("Lab "+Lab);
            Prepare("Host");Prepare("Peer");
            if(args.Length==1&&args[0]=="--files"){
                foreach(string role in new[]{"Host","Peer"})F.WriteAllBytes(Config(role),Exchange.Encode(
                    new{role=role,a=0,b=1,c=2,test_run_id=Id,scenario_id="S1",world_generation="world1",build=Exchange.Build,protocol=1}));
                FieldFixFiles();Console.WriteLine("PASS "+cases.Count);return 0;
            }
            if(args.Length==0){
                FieldPairs();Live();Faults();NativeFaults();SealTests();FieldFixFiles();ScopeTests();PayloadTests();FieldCases();
            }else if(args.Length!=1||args[0]!="--p0")throw new Exception("unknown fixture selection");
            P0Loopback();
            string summary=Js.Serialize(new{lab=Lab,passed=cases.Count,tests=cases,actual_executable=true,
                transport="TLS loopback",input="synthetic",restricted_path=true,clean_machine=false,game=false});
            F.WriteAllText(P.Combine(Bin,"results.json"),summary,U);
            Console.WriteLine("PASS "+cases.Count);return 0;
        }catch(Exception e){Console.Error.WriteLine(e);return 1;}
    }
}
