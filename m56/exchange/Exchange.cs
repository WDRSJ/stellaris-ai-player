// Windows .NET Framework 4.7.2+. No store enrollment, external dependencies or privilege changes.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Security;
using System.Net.Sockets;
using System.Security.Authentication;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Web.Script.Serialization;
using Map = System.Collections.Generic.Dictionary<string,object>;
using F = System.IO.File;
using D = System.IO.Directory;
using P = System.IO.Path;

class Exchange {
    // This is a frame-size bound, not an action registry. Only the native
    // ActionProfiles intersection can authorize named actions. Preserve all
    // words and their order, including a shorter peer's legacy prefix.
    const int ProfilePrefixWords = 4, ProfileWireWords = 32;
    internal const string Build = "M5.6-p0-20261221.10";
    const int MaxRow = 16384, MaxRows = 100000, MaxConfig = 32768;
    static readonly UTF8Encoding U = new UTF8Encoding(false,true);
    static readonly string[] Identity = "test_run_id scenario_id world_generation role build protocol a b c".Split();
    static readonly string[] Required = "session_id pid operation_id command_id tick game_date monotonic_ms stage controllers state world_verified".Split();
    static readonly string[] Values = ("country_id queue_id order_id method status event planet_id fleet_id army_id war_id design_id ship_id system_id queue_item_id operation_phase accepted confirmed reason local_generation source sequence controller_count simulation_hours order_count native_ai_suppressed amount_raw cost_complete request_id action category observed_stage origin ai_flag ai_country colony_id district_key native_valid source_verified current_serial_known control_scope member_change binding_state control_mode authorization target_fleet_id native_order_id operation_confirmed readback_confirmed submitted charge_matches_quote delivery_confirmed completion_confirmed war_end_confirmed terms_confirmed selection_confirmed resolution_confirmed mode domain enabled dsh_managed membership_generation roster_verified read_revoked world_source control_source tick_source record_schema member_a member_b member_a_tick member_b_tick native_session_verified native_local_key native_role session_epoch queued_ms capture_seq clock_source write_start_ms previous_write_ms").Split();
    static readonly string[] Diagnostic = "local_generation source sequence membership_generation record_schema session_epoch queued_ms capture_seq clock_source write_start_ms previous_write_ms native_role native_local_key".Split();
    static readonly string[] SessionNumbers=("step_before step_after hours_before revoked_at_generation revoked_at_ms callback_count inspect_success last_callback_ms session_update_reentries dispatch_callbacks dispatch_success dispatch_last_ms "+
        "reject_context reject_state reject_idler reject_mode reject_loading reject_transport reject_role reject_backlink reject_count reject_member reject_local reject_changed "+
        "observer_hits build_hits unsupported_types read_failures target_filtered raw_records source_confirmed budget_used projected_records category_hook_mask category_hits").Split();
    static readonly string[] SessionNames="phase qualification_state qualification_reason revocation_reason install_state profile_result create_result enable_result callback_state inspect_reason session_source dispatch_install dispatch_profile dispatch_reason".Split();
    static readonly string[] Baseline = "1623423360 1928831043 1934610438 2660548454 937289339 1918281610 1887282318 3082164342 1915620447 2475617894 2815767345 2131014154 2812860898 2812925242 2743333016 3004569270 playset_26_1_real_space_compat".Split();
    static JavaScriptSerializer Json {get{return new JavaScriptSerializer{MaxJsonLength=MaxConfig,RecursionLimit=8};}}
    internal static byte[] Encode(object v){return U.GetBytes(Json.Serialize(v));}
    static void Require(bool ok,string why){if(!ok) throw new InvalidDataException(why);}
    static string Token(object v) {
        Require(v is string && Regex.IsMatch((string)v, @"\A[A-Za-z0-9_.:+/-]{1,128}\z"),"invalid_id");
        return (string)v;
    }
    static string Label(object v){
        string s=Token(v);
        Require(Regex.IsMatch(s,@"\A[a-zA-Z0-9_-]{1,48}\z") && !Regex.IsMatch(s,@"\A(CON|PRN|AUX|NUL|COM[0-9]|LPT[0-9])\z",RegexOptions.IgnoreCase),"invalid_run_label");
        return s;
    }
    static long UInt(object v,long max=Int64.MaxValue){
        Require(v is int || v is long,"integer_required");
        long n=Convert.ToInt64(v);
        Require(n>=0 && n<=max,"out_of_range");
        return n;
    }
    static Map Object(object v){Require(v is Map,"object_required"); return (Map)v;}
    static void Keys(Map m,IEnumerable<string> keys){
        Require(m.Count==keys.Count() && keys.All(m.ContainsKey),"wrong_fields");
    }
    // Wire values have a deliberately small grammar. This rejects duplicate keys,
    // controls, escapes, non-JSON extensions and unbounded nesting before decoding.
    sealed class Syntax {
        readonly string s; int pos;
        static readonly Regex lexeme=new Regex(@"\G(?:[A-Za-z0-9_.:+/=-]*""|(?:true|false|null|-?(?:0|[1-9][0-9]*)))");
        void Space(){while(pos<s.Length && (s[pos]==' '||s[pos]=='\t')) pos++;}
        bool Take(char c){Space();if(pos>=s.Length||s[pos]!=c)return false;pos++;return true;}
        string Scalar(bool key){
            bool str=Take('"');
            var m=lexeme.Match(s,pos);
            Require(m.Success && m.Value.EndsWith("\"")==str && (!key||str),"invalid_scalar");
            pos+=m.Length;
            return m.Value;
        }
        void Value(int d){
            Require(d<=5,"nesting_limit");
            if(!Take('{')){Scalar(false);return;}
            if(Take('}'))return;
            var fields=new HashSet<string>();
            do {
                Require(fields.Add(Scalar(true)),"duplicate_key");
                Require(Take(':'),"colon_required"); Value(d+1);
            }while(Take(','));
            Require(Take('}'),"invalid_object");
        }
        public Syntax(string t){s=t;Value(0);Space();Require(pos==s.Length,"trailing_data");}
    }
    internal static Map Parse(byte[] bytes){
        Require(bytes.Length>0 && bytes.Length<=MaxConfig,"invalid_size");
        string s=U.GetString(bytes);new Syntax(s);
        return Object(Json.DeserializeObject(s));
    }
    static byte[] Read(string path,int limit=MaxConfig){
        return ReadShared(path,limit);
    }
    // Each file has one producer. Readers may deny FILE_SHARE_DELETE briefly
    // (e.g. an old status tool). Retry the rename only, never the operation.
    static bool Sharing(Exception e){
        int win32=e.HResult&65535;
        return (e is IOException||e is UnauthorizedAccessException)&&(win32==5||win32==32||win32==33);
    }
    internal static void Save(string path,byte[] bytes,bool durable=true,bool exclusive=false){
        D.CreateDirectory(P.GetDirectoryName(path));
        string tmp=path+"."+Guid.NewGuid().ToString("N")+".pending";
        try{
            using(var file=new FileStream(tmp,FileMode.CreateNew,FileAccess.Write,FileShare.None)){
                file.Write(bytes,0,bytes.Length);file.Flush(durable);
            }
            for(int i=0;;i++){
                try{if(!exclusive&&F.Exists(path))F.Replace(tmp,path,null);else F.Move(tmp,path);return;}
                catch(Exception e){if(i>=3||!Sharing(e))throw;Thread.Sleep(10<<i);}
            }
        }finally{
            if(F.Exists(tmp))try{F.Delete(tmp);}catch(IOException){}catch(UnauthorizedAccessException){}
        }
    }
    static void SaveJson(string path,object v){Save(path,Encode(v));}
    internal static string Chunk(string dir,int n){return P.Combine(dir,n.ToString("D8",CultureInfo.InvariantCulture)+".json");}
    static void CheckIdentity(Map cfg,string role,bool offline=false) {
        Keys(cfg,Identity);
        string build=Token(cfg["build"]);
        const string prior=@"\AM5\.6-(?:p0-202612(?:15\.[1-4]|16\.[1-8]|17\.(?:[1-9]|1[0-6]))|rc([234])-20261214\.\1)\z";
        Require((build==Build||offline&&Regex.IsMatch(build,prior))&&
            UInt(cfg["protocol"])==1 && (string)cfg["role"]==role,"build_protocol_or_role");
        foreach(var k in Identity.Take(3))Label(cfg[k]);
        Require(new[]{"a","b","c"}.Select(k=>UInt(cfg[k],4294967294L)).Distinct().Count()==3,"country_roster");
    }
    internal static Map Validate(byte[] bytes,Map expected) {
        Require(bytes.Length<=MaxRow,"record_size");
        var row=Parse(bytes); Keys(row,Identity.Concat(Required));
        foreach(var k in Identity)Require(Equals(row[k],expected[k]),"wrong_"+k);
        Token(row["session_id"]);Token(row["stage"]);
        Require(UInt(row["pid"],UInt32.MaxValue)>0,"pid_required");
        UInt(row["monotonic_ms"]);
        Require(row["world_verified"] is bool,"world_verified_required");
        if(row["tick"]!=null)UInt(row["tick"]);
        foreach(string k in new[]{"game_date","operation_id","command_id"})if(row[k]!=null)Token(row[k]);
        if(row["controllers"]!=null){
            var ctl=Object(row["controllers"]);
            Keys(ctl,new[]{"a","b","c"});
            foreach(var v in ctl.Values)Token(v);
        }
        if(row["state"]!=null)foreach(var p in Object(row["state"])){
            if(p.Key=="event_definition"&&p.Value is string){Token(p.Value);continue;}
            if(p.Key=="alloys_raw"){
                long amount;
                Require((p.Value is int||p.Value is long||p.Value is string)&&
                    long.TryParse(Convert.ToString(p.Value,CultureInfo.InvariantCulture),NumberStyles.AllowLeadingSign,CultureInfo.InvariantCulture,out amount),"invalid_alloy_amount");continue;
            }
            if(SessionNumbers.Contains(p.Key)||"army_count design_stage_count scope_country zone_id district_id zone_slot_id event_instance_id event_definition option_index observed_system_id history_option building_id deposit_id species_id starbase_id".Split().Contains(p.Key)){UInt(p.Value);continue;}
            if(SessionNames.Contains(p.Key)||p.Key=="build_type"||p.Key=="build_key"||p.Key=="previous_district_key"){Token(p.Value);continue;}
            if(p.Key=="diagnostic_only"||p.Key=="peer_post_hook"||p.Key=="army_retreat"){Require(p.Value is bool,"invalid_boolean");continue;}
            Require(Values.Contains(p.Key),"unknown_state_key");
            if(p.Value==null)continue;
            if(p.Key=="record_schema")Require(Equals(p.Value,2)||Equals(p.Value,3),"unsupported_schema");
            if(p.Key.EndsWith("_id") && p.Key!="order_id" && p.Key!="request_id" && p.Key!="native_order_id"){UInt(p.Value,4294967294L);continue;}
            if(p.Key=="source" && p.Value is string &&
                !new[]{"before","after","validate","receive","broadcast","ai_drain","ui_post"}.Contains((string)row["stage"])){
                Token(p.Value);continue;
            }
            if(p.Key=="source"||p.Key=="order_count"||p.Key=="sequence"||p.Key=="local_generation"||p.Key=="controller_count"||p.Key=="simulation_hours"){UInt(p.Value);continue;}
            if(p.Key=="read_revoked"||p.Key=="roster_verified"||p.Key=="native_session_verified"||p.Key=="source_verified"||p.Key=="current_serial_known"||p.Key=="native_valid"||p.Key=="accepted"||p.Key=="confirmed"||p.Key=="native_ai_suppressed"||p.Key=="cost_complete"){Require(p.Value is bool,"invalid_boolean");continue;}
            if("record_schema membership_generation member_a member_b member_a_tick member_b_tick native_local_key session_epoch queued_ms capture_seq write_start_ms previous_write_ms".Split().Contains(p.Key)){UInt(p.Value);continue;}
            if(!(p.Value is bool || p.Value is int || p.Value is long))Token(p.Value);
        }
        if(DiagnosticOnly(row)||HasStage(row,"command_category")||Equals(Field(row,"origin"),"vtable_only"))
            Require(row["command_id"]==null&&row["operation_id"]==null,"diagnostic_command_identity");
        return row;
    }

    // Files are one original UTF-8 record per numbered segment. A missing number
    // blocks a positive result even when later segments are already on disk.
    internal sealed class Store {
        readonly Map expected;
        readonly string dir;
        internal readonly List<Map> Rows=new List<Map>();
        internal int Highest;
        internal int Count{get{return Rows.Count;}}
        readonly bool reading;
        long producer;
        internal Store(string folder,Map cfg,bool readOnly=false){
            expected=cfg;dir=folder;reading=readOnly;
            if(readOnly)Require(D.Exists(dir),"missing_segment_directory");else D.CreateDirectory(dir);
            Require((F.GetAttributes(dir)&FileAttributes.ReparsePoint)==0,"linked_store");
            foreach(string f in D.GetFiles(dir,"*.json")){
                Require((F.GetAttributes(f)&FileAttributes.ReparsePoint)==0,"linked_segment");
                Require(Regex.IsMatch(P.GetFileName(f),@"^[0-9]{8}\.json$"),"unexpected_segment");
                int n=int.Parse(P.GetFileNameWithoutExtension(f));
                Require(n>0&&n<=MaxRows,"segment_number");
                Highest=Math.Max(Highest,n);
            }
            Reload();
        }
        internal void BindProducer(long pid){
            if(reading||!Equals(expected["scenario_id"],"P0"))return;
            Require(pid>0&&(producer==0||producer==pid),"capture_producer_changed");
            producer=pid;
        }
        Map CheckRow(byte[] bytes){
            var row=Validate(bytes,expected);
            BindProducer(UInt(row["pid"]));return row;
        }
        void Reload(){
            while(Count<Highest && F.Exists(Chunk(dir,Count+1)))Rows.Add(CheckRow(Get(Count+1)));
        }
        internal byte[] Get(int n){
            var file=Chunk(dir,n);
            Require((F.GetAttributes(file)&FileAttributes.ReparsePoint)==0,"linked_segment");
            return Read(file,MaxRow);
        }
        internal string Append(int n, byte[] bytes){
            Require(!reading,"offline_read_only");
            Require(n>0 && n<=MaxRows,"segment_number");
            if(n>Count+1)return "gap";
            if(n<=Count){
                Require(Get(n).SequenceEqual(bytes),"segment_conflict");
                return "duplicate";
            }
            Map row=CheckRow(bytes);
            try{Save(Chunk(dir,n),bytes,true,true);}
            catch(IOException){
                if(!F.Exists(Chunk(dir,n)))throw;
                Require(Get(n).SequenceEqual(bytes),"segment_conflict");
            }
            Highest=Math.Max(Highest,n);Rows.Add(row);Reload();return "persisted";
        }
    }
    internal sealed class Capture {
        readonly string path;
        internal readonly Store Local;
        long offset;
        int index;
        internal bool Partial;
        internal Capture(string file,Store store){path=file;Local=store;}
        internal void Poll(){
            if(!F.Exists(path)){
                Require(Local.Highest==0,"source_missing");return;
            }
            Require((F.GetAttributes(path)&FileAttributes.ReparsePoint)==0,"linked_source");
            using(var f=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.ReadWrite)){
                Require(f.Length>=offset,"source_truncated");f.Position=offset;
                var buf=new List<byte>();int b;
                while((b=f.ReadByte())!=-1){
                    if(b!=10){Require(buf.Count<MaxRow,"line_too_long");buf.Add((byte)b);continue;}
                    if(buf.Count>0 && buf[buf.Count-1]==13)buf.RemoveAt(buf.Count-1);
                    Require(Local.Append(index+1,buf.ToArray())!="gap","source_gap");
                    index++;offset=f.Position;buf.Clear();
                }
                Partial=buf.Count>0;
                Require(index==Local.Highest,"incomplete_source");
            }
        }
    }

    // Only the launcher's declared order and one installed version leave the
    // machine. No filesystem paths or unknown local mod names are sent.
    static Map EnvironmentSummary(string root,string checksum){
        string order="unknown",perf="unknown";
        try {
            var mods=Object(Json.DeserializeObject(U.GetString(Read(P.Combine(root,"dlc_load.json"))).TrimStart('\uFEFF')));
            var enabled=(object[])mods["enabled_mods"];
            if(enabled.Length<=256)order=string.Join(":",enabled.Select(o=>{
                string m=(o as string??"").Replace('\\','/');
                if(m=="mod/playset_26_1_real_space_compat.mod")return Baseline.Last();
                Match match=Regex.Match(m,@"\Amod/ugc_([0-9]{1,15})\.mod\z");
                return match.Success?match.Groups[1].Value:"unknown";
            }));
        }catch(Exception){order="unknown";}
        try {
            var manifest=Object(Json.DeserializeObject(U.GetString(Read(P.Combine(root,"plugins","stellaris-perf","stl-plugin.json"))).TrimStart('\uFEFF')));
            string version=(string)manifest["version"];
            if(Regex.IsMatch(version,@"\A[0-9.]{1,24}\z"))perf=version;
        }catch(Exception){perf="unknown";}
        return new Map{{"mods",order},{"performance_manifest",perf},{"menu_checksum",checksum}};
    }
    static void ValidateEnvironment(Map env){
        Keys(env,new[]{"mods","performance_manifest","menu_checksum"});
        string mods=(string)env["mods"];
        Require(mods.Length<=8192 && (mods==""||mods.Split(':').All(m=>m=="unknown"||m==Baseline.Last()||Regex.IsMatch(m,@"\A[0-9]{1,15}\z"))),"invalid_mod_reference");
        Require(Regex.IsMatch((string)env["performance_manifest"],@"\A(unknown|[0-9.]{1,24})\z"),"invalid_performance_version");
        Require(Regex.IsMatch((string)env["menu_checksum"],@"\A(unknown|[0-9a-f]{4})\z"),"invalid_menu_checksum");
    }
    static object Diff(Map env){
        if(env==null)return null;
        var mods=((string)env["mods"]).Split(':');
        return new{configured=env,reference_26_1=Baseline,missing=Baseline.Except(mods).ToArray(),
            additional=mods.Except(Baseline).ToArray(),same_order=mods.SequenceEqual(Baseline),loaded_verified=false};
    }
    static readonly string[] HealthFields="capacity offered queued inflight peak written projected dropped write_failed first_gap last_gap gap timed_out closed complete pid last_write_ms clock".Split();
    static readonly string[] PublishFields="first_error first_error_ms first_win32 publish_failures first_publish_step first_publish_win32 first_publish_ms publish_pending publish_recovered last_publish_ms".Split();
    internal static Map CheckHealth(object value){
        if(value==null)return null;
        var h=Object(value);
        if(h.ContainsKey("first_error")){
            Keys(h,HealthFields.Concat(PublishFields));
            foreach(var k in PublishFields){
                if(k=="first_error"||k=="first_publish_step"){
                    if(!Equals(h[k],""))Token(h[k]);
                }else if(k=="publish_pending"||k=="publish_recovered")Require(h[k] is bool,"capture_flag");
                else UInt(h[k]);
            }
        }else Keys(h,HealthFields);
        foreach(var field in HealthFields){
            if(field=="clock")Require(Equals(h[field],"GetTickCount64"),"capture_clock");
            else if(field=="closed"||field=="complete"||field=="timed_out"||field=="gap")Require(h[field] is bool,"capture_flag");
            else UInt(h[field]);
        }
        Require(UInt(h["offered"])==UInt(h["written"])+UInt(h["queued"])+UInt(h["inflight"])+UInt(h["dropped"])+UInt(h["write_failed"])&&
            UInt(h["projected"])<=UInt(h["written"])&&UInt(h["queued"])<=UInt(h["capacity"])&&UInt(h["inflight"])<=1,"capture_accounting");
        return h;
    }
    static bool SealClaim(Map h){
        return h!=null&&(bool)h["complete"]&&(bool)h["closed"]&&!(bool)h["gap"]&&!(bool)h["timed_out"]&&
            (!h.ContainsKey("first_error")||Equals(h["first_error"],"")&&Equals(h["publish_pending"],false)&&
                (UInt(h["publish_failures"])==0||Equals(h["publish_recovered"],true)))&&
            UInt(h["dropped"])==0&&UInt(h["write_failed"])==0&&UInt(h["offered"])==UInt(h["written"])&&
            UInt(h["first_gap"])==0&&UInt(h["last_gap"])==0&&UInt(h["projected"])>0&&
            UInt(h["queued"])==0&&UInt(h["inflight"])==0;
    }
    internal static bool Healthy(Map h,Store s){
        if(!SealClaim(h)||UInt(h["projected"])!=s.Count||s.Highest!=s.Count)return false;
        long previous=0,started=0;
        foreach(var r in s.Rows){
            if(!Native(r)||!Equals(h["pid"],r["pid"])||!Equals(Field(r,"clock_source"),h["clock"])||
               Field(r,"capture_seq")==null||Field(r,"queued_ms")==null||Field(r,"write_start_ms")==null)return false;
            long n=UInt(Field(r,"capture_seq")),queued=UInt(Field(r,"queued_ms")),write=UInt(Field(r,"write_start_ms"));
            // Local raw diagnostic lines share this queue, allowing nonconsecutive ids.
            if(n<=previous||n>UInt(h["offered"])||UInt(r["monotonic_ms"])>queued||
                queued>write||write<started||write>UInt(h["last_write_ms"]))return false;
            previous=n;started=write;
        }
        return true;
    }
    static object Field(Map r,string name){
        object v;return r["state"] is Map&&Object(r["state"]).TryGetValue(name,out v)?v:null;
    }
    static bool Native(Map r){return Equals(Field(r,"record_schema"),2)||Equals(Field(r,"record_schema"),3);}
    static bool DiagnosticOnly(Map r){
        return Equals(Field(r,"diagnostic_only"),true)||Field(r,"scope_country")!=null||HasStage(r,"build_diagnostic");
    }
    static bool HasStage(Map r,string name){return Equals(r["stage"],name);}
    static string Command(Map r){return Convert.ToString(r["command_id"]);}
    static bool Sequence(Map r) {
        if(Field(r,"source")==null || Field(r,"sequence")==null||r["command_id"]==null||r["operation_id"]==null||
            UInt(Field(r,"sequence"))==0||UInt(Field(r,"sequence"))>=UInt32.MaxValue||UInt(Field(r,"source"))>=UInt32.MaxValue)return false;
        string key=Field(r,"source")+"-"+Field(r,"sequence");
        return Command(r)==key&&Equals(r["operation_id"],"native-"+key)&&Equals(Field(r,"current_serial_known"),true);
    }
    static bool HasRoster(Map r) {
        return Equals(Field(r,"roster_verified"),true)&&Field(r,"member_a")!=null&&Field(r,"member_b")!=null&&
            !Equals(Field(r,"member_a"),Field(r,"member_b"))&&Equals(Field(r,"native_session_verified"),true)&&
            Equals(Field(r,"native_role"),r["role"])&&Equals(Field(r,"native_local_key"),Field(r,Equals(r["role"],"Host")?"member_a":"member_b"))&&
            r["tick"]!=null&&Equals(Field(r,"member_a_tick"),r["tick"])&&Equals(Field(r,"member_b_tick"),r["tick"]);
    }
    static bool Origin(Map r,string stage,int ai){
        return HasStage(r,stage)&&Equals(r["role"],"Host")&&Equals(Field(r,"native_role"),"Host")&&
            Equals(Field(r,"origin"),stage)&&Equals(Field(r,"source_verified"),true)&&Equals(Field(r,"ai_flag"),ai)&&
            Equals(Field(r,"current_serial_known"),false)&&r["command_id"]==null&&Field(r,"source")!=null&&
            Equals(Field(r,"source"),Field(r,"native_local_key"))&&Equals(Field(r,"source"),Field(r,"member_a"));
    }
    static bool Stable(List<Map> rows){
        // Preparation rows remain in the ledger. They do not define the bound
        // roster, and a revocation at any point still invalidates the run.
        var eligible=rows.Where(r=>!Equals(Field(r,"record_schema"),3)||Equals(Field(r,"qualification_state"),"active")).ToList();
        var visible=eligible.Where(r=>Field(r,"member_a")!=null).ToList();
        return visible.Count>0&&rows.All(r=>!HasStage(r,"stopped")&&!HasStage(r,"observer_unavailable")&&!Equals(Field(r,"read_revoked"),true))&&
            visible.Select(r=>Field(r,"member_a")).Distinct().Count()==1&&visible.Select(r=>Field(r,"member_b")).Distinct().Count()==1&&
            visible.Select(r=>Field(r,"membership_generation")).Distinct().Count()==1&&
            visible.Select(r=>Field(r,"local_generation")).Distinct().Count()==1&&
            visible.Select(r=>r["session_id"]).Distinct().Count()==1&&visible.Select(r=>r["pid"]).Distinct().Count()==1&&
            eligible.Where(r=>Field(r,"session_epoch")!=null).Select(r=>Field(r,"session_epoch")).Distinct().Count()==1;
    }
    static bool Boundaries(List<Map> rows,string[] executed){
        for(int i=0;i<executed.Length;i++){
            var before=rows[2*i];var after=rows[2*i+1];
            if(!HasStage(before,"before")||!HasStage(after,"after")||Command(before)!=Command(after)||
                UInt(before["monotonic_ms"])>UInt(after["monotonic_ms"])||!Equals(before["session_id"],after["session_id"])||
                !Equals(before["pid"],after["pid"]))return false;
        }
        return true;
    }
    static readonly string[] Payload={"country_id","queue_id","ai_flag","colony_id"};
    static readonly string[] Detail={"district_key","build_type","build_key","zone_id","district_id","previous_district_key","zone_slot_id","building_id","deposit_id","species_id","starbase_id","design_id"};
    static bool Ref(Map row,string name){
        long value=Number(row,name);
        return value>=0&&value<UInt32.MaxValue;
    }
    // Same shapes as m51::payload::inspect. A clear-blocker has two
    // references and no definition. Ships have no colony and no C grant.
    static bool Profiled(Map r){
        var key=Field(r,"build_key");
        string type=Convert.ToString(Field(r,"build_type"));
        if(Field(r,"starbase_id")!=null||Field(r,"design_id")!=null)return false;
        if(type!="district"&&type!=""&&Field(r,"district_key")!=null||
           type!="building"&&type!="upgrade_building"&&type!="replace_building"&&type!="repair_building"&&Field(r,"zone_id")!=null||
           type!="upgrade_building"&&type!="replace_building"&&type!="repair_building"&&Field(r,"building_id")!=null||
           type!="replace_district"&&Field(r,"previous_district_key")!=null||
           type!="zone"&&(Field(r,"district_id")!=null||Field(r,"zone_slot_id")!=null)||
           type!="clear_deposit_blocker"&&Field(r,"deposit_id")!=null||
           type!="army"&&Field(r,"species_id")!=null)return false;
        switch(type){
            case "":return Field(r,"district_key") is string&&(key==null||Equals(key,Field(r,"district_key")));
            case "district":return key!=null&&Equals(key,Field(r,"district_key"));
            case "replace_district":return key!=null&&Field(r,"previous_district_key") is string&&!Equals(key,Field(r,"previous_district_key"));
            case "zone":return key!=null&&Ref(r,"district_id")&&Ref(r,"zone_slot_id");
            case "building":return key!=null&&Ref(r,"zone_id");
            case "replace_building":case "repair_building":
            case "upgrade_building":return key!=null&&Ref(r,"zone_id")&&Ref(r,"building_id");
            case "clear_deposit_blocker":return key==null&&Ref(r,"deposit_id");
            case "army":return key!=null&&Ref(r,"species_id");
            default:return false;
        }
    }
    static bool SameCommand(Map l,Map r){
        return Sequence(l)&&Sequence(r)&&Command(l)==Command(r)&&Equals(Field(l,"country_id"),l["c"])&&
            !DiagnosticOnly(l)&&!DiagnosticOnly(r)&&Profiled(l)&&Detail.All(k=>Equals(Field(l,k),Field(r,k)))&&
            Payload.All(k=>Field(l,k)!=null&&Equals(Field(l,k),Field(r,k)));
    }
    // Join passive ship observations separately. Never mint command IDs or
    // use a matched diagnostic serial as an accepted or executed operation.
    static string ShipSerial(Map r){
        if(!Equals(Field(r,"current_serial_known"),true)||!Ref(r,"source")||!Ref(r,"sequence")||
           UInt(Field(r,"sequence"))==0)return null;
        return Field(r,"source")+"-"+Field(r,"sequence");
    }
    static bool ShipRow(Map r){
        var type=Convert.ToString(Field(r,"build_type"));
        return DiagnosticOnly(r)&&(type=="military_ship"||type=="colony_ship")&&
            (HasStage(r,"receive")||HasStage(r,"broadcast")||HasStage(r,"validate")||HasStage(r,"before")||HasStage(r,"after"));
    }
    static bool ShipStages(List<Map> rows,bool host){
        string[] phases=host?new[]{"validate","broadcast","before","after"}:new[]{"receive","validate","before","after"};
        return rows.Select(r=>(string)r["stage"]).SequenceEqual(phases)&&
            Equals(Field(rows[host?0:1],"native_valid"),true)&&
            rows.All(r=>Equals(r["pid"],rows[0]["pid"])&&Equals(r["session_id"],rows[0]["session_id"])&&
                Equals(Field(r,"local_generation"),Field(rows[0],"local_generation")));
    }
    static Map ShipDiagnostics(Store host,Store peer){
        var h=host.Rows.Where(ShipRow).ToLookup(ShipSerial);var p=peer.Rows.Where(ShipRow).ToLookup(ShipSerial);
        int paired=0,unresolved=0;
        foreach(string id in h.Select(g=>g.Key).Union(p.Select(g=>g.Key)).Where(k=>k!=null)){
            var left=h[id].ToList();var right=p[id].ToList();
            if(!ShipStages(left,true)||!ShipStages(right,false)){unresolved++;continue;}
            var first=left[0];
            if(!Ref(first,"scope_country")||!Ref(first,"queue_id")||!Ref(first,"starbase_id")||!Ref(first,"design_id")||
               Field(first,"ai_flag")==null||Field(first,"colony_id")!=null||
               (Equals(Field(first,"build_type"),"colony_ship")?!Ref(first,"species_id"):Field(first,"species_id")!=null)||
               !left.Concat(right).All(r=>Field(r,"reason")==null&&Field(r,"colony_id")==null&&
                   Detail.Concat(new[]{"scope_country","queue_id","ai_flag"}).All(k=>Equals(Field(first,k),Field(r,k))))){
                unresolved++;continue;
            }
            paired++;
        }
        return new Map{{"scope","diagnostic_only"},{"matched_payload_chains",paired},{"unresolved",unresolved},
            {"host_no_serial",h[null].Count()},{"peer_no_serial",p[null].Count()}};
    }
    static bool Chain(List<Map> rows,string[] commands,bool host){
        // Receive may precede validation by several ticks. Stage order is
        // checked per command, apart from the common execution order below.
        var direction=host?"broadcast":"receive";
        var phases=host?new[]{"validate",direction,"before","after"}:new[]{direction,"validate","before","after"};
        var groups=rows.Where(r=>phases.Contains((string)r["stage"])).GroupBy(Command).ToDictionary(g=>g.Key,g=>g.ToList());
        if(groups.Count!=commands.Length)return false;
        foreach(string key in commands){
            List<Map> list;
            if(!groups.TryGetValue(key,out list)||!list.Select(r=>(string)r["stage"]).SequenceEqual(phases))return false;
            if(!Equals(Field(list[host?0:1],"native_valid"),true)||!list.All(r=>SameCommand(r,list[2])))return false;
        }
        return rows.Where(r=>HasStage(r,direction)).Select(Command).SequenceEqual(commands);
    }
    static bool ExpectedControllers(Map row){
        return row["controllers"] is Map&&Equals(Object(row["controllers"])["a"],"human")&&
            Equals(Object(row["controllers"])["b"],"human")&&Equals(Object(row["controllers"])["c"],"ai");
    }
    // Category signatures are secondary diagnostics only. Neither matching dates
    // nor category counts can pair an operation. Ambiguous serial reuse on either
    // side disqualifies that key; the original rows are still retained.
    static string CategorySerial(Map row){
        if(!HasStage(row,"command_category")||!Equals(Field(row,"origin"),"transport_header")||
            !Equals(Field(row,"current_serial_known"),true)||Field(row,"source")==null||
            Field(row,"sequence")==null||UInt(Field(row,"sequence"))==0||UInt(Field(row,"source"))>=UInt32.MaxValue||
            UInt(Field(row,"sequence"))>=UInt32.MaxValue)return null;
        return Field(row,"source")+"-"+Field(row,"sequence");
    }
    static string[] CategoryTargets(Map row){
        switch(Convert.ToString(Field(row,"category"))){
            case "move_army_to_orbit_command":
                return Number(row,"army_count")==1?new[]{"army_id","army_count","army_retreat","scope_country"}:null;
            case "select_event_option":return new[]{"event_instance_id","event_definition","option_index"};
            case "fleet_send_to_location":case "fleet_fly_to_coordinates":return new[]{"fleet_id","system_id"};
            default:return null;
        }
    }
    static bool SameCategory(Map a,Map b){
        var fields=CategoryTargets(a);
        return fields!=null&&Equals(Field(a,"category"),Field(b,"category"))&&
            fields.All(k=>Field(a,k)!=null&&Equals(Field(a,k),Field(b,k)))&&Equals(Field(a,"ai_flag"),Field(b,"ai_flag"));
    }
    static Map Categories(List<Map> host,List<Map> peer){
        var left=host.Where(r=>HasStage(r,"command_category")).ToList();
        var right=peer.Where(r=>HasStage(r,"command_category")).ToList();
        var h=left.ToLookup(CategorySerial);var p=right.ToLookup(CategorySerial);
        int paired=0,ambiguous=0,observed=0,differences=0,unmatched=0;
        foreach(var key in h.Select(g=>g.Key).Union(p.Select(g=>g.Key)).Where(k=>k!=null)){
            var l=h[key].ToList();var r=p[key].ToList();
            if(l.Count==0||r.Count==0){unmatched++;continue;}
            if(l.GroupBy(x=>Field(x,"observed_stage")).Any(g=>g.Count()>1)||
               r.GroupBy(x=>Field(x,"observed_stage")).Any(g=>g.Count()>1)||
               !l.Concat(r).All(x=>SameCategory(l[0],x))){ambiguous++;continue;}
            if(!Equals(Field(l[0],"observed_stage"),"broadcast")||!Equals(Field(r[0],"observed_stage"),"receive")){unmatched++;continue;}
            paired++;
            if(!MoveCategory(l[0])&&Word(l[0],"category")!="select_event_option")continue;
            if(l.Count!=3||r.Count!=3||new[]{l,r}.Any(side=>
                !Equals(Field(side[1],"observed_stage"),"execute_before")||
                !Equals(Field(side[2],"observed_stage"),"execute_after")||Field(side[2],"reason")!=null||
                side.Any(x=>!Equals(x["session_id"],side[0]["session_id"])||!Equals(x["pid"],side[0]["pid"]))))continue;
            var fields=Equals(Field(l[0],"category"),"select_event_option")?
                new[]{"history_option"}:new[]{"order_count","native_order_id","observed_system_id"};
            if(fields.Any(k=>Field(l[2],k)==null||Field(r[2],k)==null))continue;
            observed++;
            if(fields.Any(k=>!Equals(Field(l[2],k),Field(r[2],k))))differences++;
        }
        return new Map{{"host_no_serial",h[null].Count()},{"peer_no_serial",p[null].Count()},
            {"matched_transport_headers",paired},{"unmatched",unmatched},{"ambiguous",ambiguous},
            {"visible_readbacks",observed},{"different_readbacks",differences},{"scope","diagnostic_only"}};
    }
    internal static Map Dimensions(Store host,Store peer,bool continuous,Map verdict){
        var left=host.Rows.Where(r=>!DiagnosticOnly(r)).ToList();var right=peer.Rows.Where(r=>!DiagnosticOnly(r)).ToList();
        var lf=left.Where(Boundary).ToList();var rf=right.Where(Boundary).ToList();
        var pair=lf.Count>0&&lf.Count==rf.Count;
        var lcmd=lf.Where(r=>HasStage(r,"before")).Select(Command).ToArray();
        var rcmd=rf.Where(r=>HasStage(r,"before")).Select(Command).ToArray();
        var relation=pair&&lcmd.Length>0&&lf.Count==2*lcmd.Length&&rf.Count==2*rcmd.Length&&lcmd.Distinct().Count()==lcmd.Length&&
            lf.All(Sequence)&&rf.All(Sequence)&&lcmd.OrderBy(v=>v).SequenceEqual(rcmd.OrderBy(v=>v))&&
            Boundaries(lf,lcmd)&&Boundaries(rf,rcmd);
        bool stable=Stable(left)&&Stable(right);
        bool sameMembers=stable&&pair&&lf.All(HasRoster)&&rf.All(HasRoster)&&
            Equals(Field(lf[0],"member_a"),Field(rf[0],"member_a"))&&Equals(Field(lf[0],"member_b"),Field(rf[0],"member_b"));
        bool send=relation&&Chain(left,lcmd,true),receive=relation&&Chain(right,rcmd,false);
        bool ordered=send&&receive&&lcmd.SequenceEqual(rcmd)&&lf.Zip(rf,SameCommand).All(v=>v);
        bool matchingTick=ordered&&lf.Zip(rf,(l,r)=>l["tick"]!=null&&Equals(l["tick"],r["tick"])&&l["game_date"]!=null&&
            Equals(l["game_date"],r["game_date"])&&Command(l)==Command(r)&&Equals(l["stage"],r["stage"])).All(v=>v);
        // rc4 supplies no native cross-machine save/world discriminator.
        // Even a hand-edited world_verified=true is not evidence in production.
        bool world=pair&&lf.Concat(rf).All(r=>!Native(r)&&Equals(r["world_verified"],true));
        bool controls=matchingTick&&sameMembers&&lf.All(ExpectedControllers)&&rf.All(ExpectedControllers);
        string observed="insufficient";
        if(continuous&&controls&&lf.Concat(rf).All(r=>NativeReadback(r)==null))
            observed=lf.Zip(rf,(l,r)=>Equal(Shared(l),Shared(r))).All(v=>v)?"observed_equal":"observed_difference";
        return new Map{
            {"transport_integrity",continuous?"contiguous":"incomplete"},
            {"host_diagnostic_only",host.Count-left.Count},{"peer_diagnostic_only",peer.Count-right.Count},
            {"category_diagnostics",Categories(host.Rows,peer.Rows)},
            {"ship_diagnostics",ShipDiagnostics(host,peer)},
            {"other_country_ai_drain",host.Rows.Count(r=>DiagnosticOnly(r)&&HasStage(r,"ai_drain")&&Equals(Field(r,"source_verified"),true))},
            {"other_country_ui_post",host.Rows.Count(r=>DiagnosticOnly(r)&&HasStage(r,"ui_post")&&Equals(Field(r,"source_verified"),true))},
            {"peer_ui_post",peer.Rows.Count(r=>Equals(Field(r,"origin"),"ui_post")&&Equals(Field(r,"source_verified"),true)&&
                Equals(Field(r,"current_serial_known"),false)&&Field(r,"sequence")==null)},
            {"logical_world",world?"synthetic_only":"unverified"},
            {"world_label_source","pairing_only"},{"same_local_generation_required",false},
            {"membership",sameMembers?"matched_native_rows":stable?"insufficient":"missing_or_changed"},
            {"command_correlation",relation?"matched_native_source_serial":"insufficient"},
            {"host_validation_broadcast",send},{"peer_receive_validation",receive},
            {"common_order",!continuous?"invalid_window":!relation?"insufficient":!lcmd.SequenceEqual(rcmd)?"different":matchingTick?"observed_same_sequence":"incomparable"},
            {"receiver_coverage",continuous&&sameMembers&&ordered?"paired_receipt_observed_all_recipients_unverified":"insufficient"},
            {"control_consistency",controls?"human_assignments_only":sameMembers&&matchingTick?"different_or_missing":"insufficient"},
            {"hold_verified",false},{"external_authority_verified",false},{"game_ack_verified",false},
            {"observed_result_fields",observed},{"result_consistency",world&&continuous?verdict["classification"]:"unverified"},
            {"ai_drain_observed",left.Count(r=>Origin(r,"ai_drain",1))},
            {"ui_post_observed",left.Count(r=>Origin(r,"ui_post",0))},
            {"pre_serial_origin_link","unverified"},{"ordering_basis","native_source_serial_and_observed_execution_order"},
            {"scope","listed_observations_only"}
        };
    }

    static bool Equal(Map a,Map b) {
        return a.Count==b.Count && a.All(v=>b.ContainsKey(v.Key)&&Equals(v.Value,b[v.Key]));
    }
    static Map Shared(Map row){return Object(row["state"]).Where(p=>p.Key!="peer_post_hook"&&!Diagnostic.Contains(p.Key)&&!SessionNames.Contains(p.Key)&&!SessionNumbers.Contains(p.Key)).ToDictionary(p=>p.Key,p=>p.Value);}
    static bool Boundary(Map row) {return !DiagnosticOnly(row)&&(Equals(row["stage"],"before") || Equals(row["stage"],"after"));}
    static string Missing(Map row) {
        if(row["operation_id"]==null || row["command_id"]==null)return "missing_command_relation";
        if(Native(row)||!(bool)row["world_verified"])return "unverified_world";
        return NativeReadback(row);
    }
    static string NativeReadback(Map row) {
        if(row["tick"]==null || row["game_date"]==null)return "missing_simulation_window";
        if(row["controllers"]==null || row["state"]==null)return "missing_control_or_state";
        var s=Shared(row);
        if(!s.ContainsKey("country_id") || !Equals(s["country_id"],row["c"]))return "country_unconfirmed";
        if(s.ContainsKey("reason") || !s.ContainsKey("event") || !Equals(s["event"],"execute"))return "incomplete_readback";
        if(!s.ContainsKey("planet_id")&&!s.ContainsKey("ship_id"))return "missing_native_carrier";
        foreach(var k in new[]{"queue_id","order_count","amount_raw"})
            if(!s.ContainsKey(k) || s[k]==null)return "missing_native_"+k;
        if(!(s["order_count"] is int) || (int)s["order_count"]<0)return "queue_readback";
        if(Equals(Field(row,"record_schema"),3)){
            if(HasStage(row,"after")&&((int)s["order_count"]==0||Field(row,"queue_item_id")==null))return "queue_readback";
        }else if((int)s["order_count"]>1||(int)s["order_count"]!=0&&Field(row,"queue_item_id")==null)return "queue_readback";
        long amount;
        if(!long.TryParse(Convert.ToString(s["amount_raw"],CultureInfo.InvariantCulture),out amount))return "invalid_minerals";
        return null;
    }
    sealed class Window {
        internal Map Before,After;
        internal int Start,End;
        internal bool Duplicate;
        internal bool Valid(){
            return !Duplicate && Before!=null && After!=null && Start<End &&
                Equals(Before["pid"],After["pid"]) && Equals(Before["session_id"],After["session_id"]) &&
                UInt(Before["monotonic_ms"])<=UInt(After["monotonic_ms"]) && UInt(Before["tick"])<=UInt(After["tick"]);
        }
    }
    static Dictionary<string,Window> Index(Store store,Map verdict,string role,ref bool missing) {
        var windows=new Dictionary<string,Window>();
        var skipped=new Dictionary<string,int>();
        var incomplete=new Dictionary<string,int>();
        int unlinked=0;
        for(int i=0;i<store.Count;i++) {
            var row=store.Rows[i];
            if(!Boundary(row)){
                string stage=Token(row["stage"]);
                skipped[stage]=skipped.ContainsKey(stage)?skipped[stage]+1:1;
                if(row["command_id"]==null || row["operation_id"]==null)unlinked++;
                continue;
            }
            var reason=Missing(row);
            if(reason!=null){
                incomplete[reason]=incomplete.ContainsKey(reason)?incomplete[reason]+1:1;
                missing=true;continue;
            }
            string key=row["operation_id"]+"|"+row["command_id"];
            Window window;
            if(!windows.TryGetValue(key,out window))windows[key]=window=new Window();
            if(Equals(row["stage"],"before")){
                if(window.Before!=null)window.Duplicate=true;
                window.Start=i+1;window.Before=row;
            }else{
                if(window.After!=null)window.Duplicate=true;
                window.End=i+1;window.After=row;
            }
        }
        verdict[role+"_diagnostics"]=skipped;
        verdict[role+"_unlinked_diagnostics"]=unlinked;
        verdict[role+"_incomplete_boundaries"]=incomplete;
        return windows;
    }
    internal static Map Compare(Store host,Store peer,int advertised,bool partial){
        var verdict=new Map{{"classification","missing_evidence"},{"reason","incomplete_or_unverified"},
            {"host_segments",host.Count},{"peer_segments",peer.Count},{"advertised",advertised},{"paired",0},
            {"mp_supported",false},{"live_verified",false},{"platform_submission_proven",false},
            {"scope","native_execution_before_after_only"}};
        bool missing=false,windows=false;
        var hosts=Index(host,verdict,"host",ref missing);var peers=Index(peer,verdict,"peer",ref missing);
        if(partial||host.Count==0||peer.Count==0||host.Highest!=host.Count||peer.Highest!=peer.Count||peer.Count!=advertised){
            verdict["reason"]="segments_or_tail_incomplete";return verdict;
        }
        foreach(var k in hosts.Keys.Union(peers.Keys)){
            Window left,right;
            if(!hosts.TryGetValue(k,out left)||!peers.TryGetValue(k,out right)||!left.Valid()||!right.Valid()){
                verdict["reason"]="missing_duplicate_or_invalid_boundary";missing=true;continue;
            }
            if(new[]{left.Before,left.After}.Zip(new[]{right.Before,right.After},
                (a,b)=>!Equals(a["tick"],b["tick"])||!Equals(a["game_date"],b["game_date"])).Any(x=>x)){windows=true;continue;}
            bool complete=true;
            foreach(bool before in new[]{true,false}){
                var a=before?left.Before:left.After;var b=before?right.Before:right.After;
                var aState=Shared(a);var bState=Shared(b);
                var differences=aState.Keys.Intersect(bState.Keys).Where(x=>aState[x]!=null&&bState[x]!=null&&!Equals(aState[x],bState[x])).ToList();
                if(!Equal(Object(a["controllers"]),Object(b["controllers"])))differences.Add("controllers");
                if(differences.Count>0){
                    verdict["classification"]="divergent";verdict["reason"]="observed_field_difference";
                    verdict["host_segment"]=before?left.Start:left.End;verdict["peer_segment"]=before?right.Start:right.End;
                    verdict["operation_id"]=a["operation_id"];verdict["command_id"]=a["command_id"];
                    verdict["different_fields"]=differences.ToArray();
                    return verdict;
                }
                if(!Equal(aState,bState)||aState.Values.Any(v=>v==null))complete=false;
            }
            if(complete)verdict["paired"]=(int)verdict["paired"]+1;else missing=true;
        }
        if(!missing && windows){verdict["classification"]="incomparable";verdict["reason"]="different_simulation_windows";}
        else if(!missing&&(int)verdict["paired"]>0){verdict["classification"]="consistent";verdict["reason"]="matched_observable_fields";}
        else if(!missing)verdict["reason"]="no_execution_boundaries";
        return verdict;
    }
    internal string Root,Plugin,Role,Dir,PrivateFile;
    internal Map Run,Ticket,Env,RemoteEnv,LocalHealth,RemoteHealth;
    internal Capture Source;
    internal Store Peer;
    internal X509Certificate2 Cert;
    internal int Advertised=-1,Duplicates,Gaps;
    internal bool RemotePartial,RemoteError,Conflict;
    bool offline,Draining,DrainExpired,DrainIncomplete;
    bool unified,diagnosticsUnavailable;
    Process parent,manualGame;
    volatile bool forwardingOnly;
    string ownerFile;
    long ownerStarted;
    int ownerPid;
    bool ownerWritten;
    long parentDeadline=Int64.MaxValue;
    internal const int ParentDrainMs=15000;
    // Each pump join is independently bounded. Keep the automatic relaunch
    // wait tied to the actual writer-exit budget, not just the drain window.
    internal const int PumpShutdownMs=5500;
    bool hostCaptureVerified,hostFault;
    long awaitingProgress=-1;
    readonly List<string> errors=new List<string>();
    void Remember(string code){
        if(!String.IsNullOrEmpty(code)&&!errors.Contains(code)&&errors.Count<32)errors.Add(code);
    }
    void ObserveFailure(Map h,bool peer){
        if(!FailedHealth(h))return;
        string why=h.ContainsKey("first_error")?(string)h["first_error"]:"";
        if(why=="")why=UInt(h["write_failed"])>0?"write_failed":UInt(h["dropped"])>0?"dropped":
            (bool)h["gap"]?"capture_gap":(bool)h["timed_out"]?"capture_timeout":"capture_incomplete";
        Remember((peer?"remote_":"")+why);
    }
    string replayFailure;
    long sealStart;
    internal const int DrainLimitMs=15000;
    static readonly Stopwatch elapsed=Stopwatch.StartNew();
    internal string Bind;
    static Map WithRole(Map run,string role) {var cfg=new Map(run);cfg["role"]=role;return cfg;}
    static string Ask(string message,string fallback=""){
        Console.Write(message+(fallback==""?"":" ["+fallback+"]")+" > ");
        var line=Console.ReadLine();
        if(line==null)throw new EndOfStreamException();
        return line.Trim()==""?fallback:line.Trim();
    }
    static string RandomToken(){
        var bytes=new byte[32];
        using(var rng=RandomNumberGenerator.Create())rng.GetBytes(bytes);
        return Convert.ToBase64String(bytes);
    }
    static void ValidateTicket(Map ticket) {
        Keys(ticket,new[]{"run","endpoint","port","key","token"});
        CheckIdentity(Object(ticket["run"]),"Host");
        Require(Uri.CheckHostName((string)ticket["endpoint"])!=UriHostNameType.Unknown,"invalid_endpoint");
        Require(UInt(ticket["port"],65535)>0,"invalid_port");
        Require(Convert.FromBase64String((string)ticket["token"]).Length==32 && Convert.FromBase64String((string)ticket["key"]).Length>=256,"invalid_ticket");
    }
    static byte[] Protected(byte[] b){return ProtectedData.Protect(b,null,DataProtectionScope.CurrentUser);}
    static byte[] Unprotected(byte[] b){return ProtectedData.Unprotect(b,null,DataProtectionScope.CurrentUser);}
    internal Exchange(string root,string role) {
        Require(role=="Host"||role=="Peer","role_required");Role=role;Root=root;
        Plugin=P.Combine(root,"plugins","stellaris-ai-player");
        PrivateFile=P.Combine(root,"M56-private",Role+".json");
    }
    string RunFile{get{return P.Combine(Plugin,"m56-run.json");}}
    string RunDir{get{return P.Combine(Root,"M56-evidence",(string)Run["test_run_id"],Role);}}
    static bool IsPrivate(IPAddress a){
        if(a.AddressFamily!=AddressFamily.InterNetwork)return false;
        var b=a.GetAddressBytes();
        return b[0]==10||b[0]==172&&b[1]>=16&&b[1]<=31||b[0]==192&&b[1]==168||b[0]==100&&b[1]>=64&&b[1]<=127;
    }
    // Return only a local bind suggestion. Trust still requires an explicit
    // invitation and pinned TLS; no subnet discovery or implicit LAN trust.
    static string PreferredBind(){
        var addresses=new HashSet<string>();
        foreach(var card in System.Net.NetworkInformation.NetworkInterface.GetAllNetworkInterfaces()){
            if(card.OperationalStatus!=System.Net.NetworkInformation.OperationalStatus.Up)continue;
            foreach(var addr in card.GetIPProperties().UnicastAddresses)
                if(IsPrivate(addr.Address))addresses.Add(addr.Address.ToString());
        }
        if(addresses.Count==1)return addresses.First();
        if(addresses.Count>1)Console.WriteLine("可选本机地址 "+String.Join(", ",addresses.OrderBy(x=>x)));
        return "127.0.0.1";
    }
    static string FieldBind(){
        var choices=new List<string>();
        foreach(var card in System.Net.NetworkInformation.NetworkInterface.GetAllNetworkInterfaces()){
            if(card.OperationalStatus!=System.Net.NetworkInformation.OperationalStatus.Up)continue;
            foreach(var addr in card.GetIPProperties().UnicastAddresses){
                if(!IsPrivate(addr.Address)||choices.Contains(addr.Address.ToString()))continue;
                choices.Add(addr.Address.ToString());
                Console.WriteLine(choices.Count+". "+card.Name+"   "+card.Description+"   "+addr.Address);
            }
        }
        Require(choices.Count>0,"no_active_private_ipv4_start_your_vpn");
        if(choices.Count==1)return choices[0];
        int choice;
        while(!int.TryParse(Ask("选择双方已连通的虚拟局域网网卡序号"),out choice)||choice<1||choice>choices.Count)
            Console.WriteLine("请输入上方列出的序号。");
        return choices[choice-1];
    }
    internal void Pair(bool field=false,bool isolated=false){
        // An isolated fixture uses its own Exchange executable and mock
        // payload, independent of the installed game and its lifetime.
        bool mock=isolated&&F.Exists(P.Combine(Root,".isolated-exchange"))&&
            String.Equals(P.GetFullPath(P.Combine(Root,"exchange")),new DirectoryInfo(AppDomain.CurrentDomain.BaseDirectory).FullName.TrimEnd('\\'),StringComparison.OrdinalIgnoreCase)&&
            F.Exists(P.Combine(Plugin,"stellaris_ai_player.dll"))&&
            new FileInfo(P.Combine(Plugin,"stellaris_ai_player.dll")).Length==19&&
            F.ReadAllText(P.Combine(Plugin,"stellaris_ai_player.dll"))=="mock existence only";
        Require(mock||!Process.GetProcessesByName("stellaris").Any(),"exit_game_before_pairing");
        Require(D.Exists(Plugin)&&F.Exists(P.Combine(Plugin,"stellaris_ai_player.dll")),"install_plugin_first");
        string pfx=null;
        if(Role=="Host"){
            Run=new Map{{"role",Role},{"build",Build},{"protocol",1}};
            string id="r"+Guid.NewGuid().ToString("N").Substring(0,12);
            string world="w"+Guid.NewGuid().ToString("N").Substring(0,12);
            Run["test_run_id"]=field||unified?id:Label(Ask("Unique test_run_id",id));
            Run["scenario_id"]=field?"S1":unified?"P0":Label(Ask("Scenario (P0 enables paired AI control with explicit Host confirmation)","P0"));
            Run["world_generation"]=field||unified?world:Label(Ask("Shared test world label",world));
            if(!field&&Equals(Run["scenario_id"],"P0"))Console.WriteLine("A、B、C 任何一方均可为国家 0，必须各不相同。C 必须是获授权的独立 AI。");
            if(field){Run["a"]=0;Run["b"]=1;Run["c"]=2;}
            else foreach(var f in new[]{"a","b","c"})Run[f]=(long)UInt32.Parse(Ask(f+" country ID"),CultureInfo.InvariantCulture);
            CheckIdentity(Run,Role);
            Bind=field?(isolated?"127.0.0.1":FieldBind()):IPAddress.Parse(Ask("Local bind IP (use a reachable private interface for remote Peer)",unified?PreferredBind():"127.0.0.1")).ToString();
            var address=field?Bind:Ask("Address Peer uses (DNS name or IP)",Bind);
            int port=field?45632:int.Parse(Ask("TCP port","45632"),CultureInfo.InvariantCulture);
            if(field&&isolated){
                var probe=new TcpListener(IPAddress.Loopback,0);probe.Start();
                try{port=((IPEndPoint)probe.LocalEndpoint).Port;}finally{probe.Stop();}
            }
            if(field)Console.WriteLine("S1 新轮次已预填。请保持虚拟局域网连接。");
            using(var rsa=RSA.Create(2048)){
                var request=new CertificateRequest("CN=M56",rsa,HashAlgorithmName.SHA256,RSASignaturePadding.Pkcs1);
                using(var crt=request.CreateSelfSigned(DateTimeOffset.UtcNow.AddMinutes(-5),DateTimeOffset.UtcNow.AddDays(14))){
                    Ticket=new Map{{"run",Run},{"endpoint",address},{"port",port},
                        {"key",Convert.ToBase64String(crt.GetPublicKey())},{"token",RandomToken()}};
                    pfx=Convert.ToBase64String(crt.Export(X509ContentType.Pfx,""));
                }
            }
            // Normalize integer representation just as a Peer receives it.
            Ticket=Parse(Encode(Ticket)); Run=Object(Ticket["run"]);
        }else{
            Ticket=Parse(Convert.FromBase64String(Ask(field?"粘贴本轮主机私密配对码并回车":"Paste private Host pairing code")));
            Run=WithRole(Object(Ticket["run"]),Role);
        }
        ValidateTicket(Ticket);CheckIdentity(Run,Role);
        if(field)Require(FixedScene(Run),"wrong_scenario_or_countries");
        if(unified){
            Require(P0Run,"expected_p0");
            PrivateFile=PrivateFor(Run);
            Require(!F.Exists(PrivateFile),"use_fresh_invitation");
            Console.WriteLine("确认同一隔离局 "+Run["test_run_id"]+"  A="+Run["a"]+" B="+Run["b"]+" C="+Run["c"]+
                "  Host "+Ticket["endpoint"]+":"+Ticket["port"]+"。配对不授权写入。");
            Require(Ask("同意此联络与本轮状态交换请键入 Y","N").Equals("Y",StringComparison.OrdinalIgnoreCase),"pair_cancelled");
        }
        Require(PristineRound(),"use_fresh_run_id");
        var checksum=field?"unknown":Ask("Optional main menu checksum (4 hex characters)","unknown").ToLowerInvariant();
        ValidateEnvironment(EnvironmentSummary(Root,checksum));
        var config=new Map{{"ticket",Ticket},{"pfx",pfx},{"bind",Bind},{"menu",checksum}};
        var secured=Convert.ToBase64String(Protected(Encode(config)));
        SaveJson(PrivateFile,new{protected_data=secured});SaveJson(RunFile,Run);
        if(unified)Console.WriteLine("已配对 "+Role+" "+Run["test_run_id"]+"。双方正常启动游戏后自动联络。");
        else if(!field)Console.WriteLine("Paired "+Role+" "+Run["test_run_id"]+". Start run on both machines.");
        if(field)Console.WriteLine(Role=="Host"?"请只把下方长串配对码私发给朋友。本窗口会自动等待，不用再打开其他程序。":"配对已保存。请保持虚拟局域网连接，等采集窗口确认连接。");
        if(Role=="Host")PrintTicket();
    }
    string PrivateFor(Map identity){
        return P.Combine(Root,"M56-private","unified",Label(identity["test_run_id"]),Role+".json");
    }
    void PrintTicket(){
        Require(Role=="Host","host_only");
        Console.WriteLine("Private single-run pairing code (send only to the intended Peer):");
        Console.WriteLine(Convert.ToBase64String(Encode(Ticket)));
    }
    internal void Open(bool ticketOnly=false){
        if(unified){
            var pointer=Parse(Read(RunFile));CheckIdentity(pointer,Role);
            PrivateFile=PrivateFor(pointer);
        }
        var data=Parse(Unprotected(Convert.FromBase64String((string)Parse(Read(PrivateFile))["protected_data"])));
        Ticket=Object(data["ticket"]);ValidateTicket(Ticket);
        Run=WithRole(Object(Ticket["run"]),Role);
        Require(Equal(Parse(Read(RunFile)),Run),"plugin_run_mismatch");
        Env=EnvironmentSummary(Root,(string)data["menu"]);ValidateEnvironment(Env);
        Bind=(string)data["bind"];
        if(Role=="Host")Cert=new X509Certificate2(Convert.FromBase64String((string)data["pfx"]),"",X509KeyStorageFlags.UserKeySet);
        if(ticketOnly)return;
        if(unified)CheckOwner();
        string identity=P.Combine(RunDir,"run.json");
        if(D.Exists(RunDir)){
            Require((F.GetAttributes(RunDir)&FileAttributes.ReparsePoint)==0,"linked_round");
            Require(F.Exists(identity)&&Equal(Parse(Read(identity)),Run),"existing_run_mismatch");
        }
        try {
            D.CreateDirectory(RunDir);
            if(!F.Exists(identity))SaveJson(identity,Run);
            Dir=RunDir;
            Source=new Capture(P.Combine(Plugin,"m56-"+Run["test_run_id"]+".jsonl"),new Store(P.Combine(Dir,"local"),Run));
            if(ownerPid>0)Source.Local.BindProducer(ownerPid);
            Restore(Dir);
        }catch(Exception e){
            if(!P0Run||(!(e is IOException)&&!(e is UnauthorizedAccessException)))throw;
            // Only a storage failure is degradable. Identity, malformed state,
            // authentication and build mismatches never use this path.
            diagnosticsUnavailable=true;Dir=null;
            Remember(Reason(e));
            Console.Error.WriteLine("本轮诊断目录不可写。仅交换已核实的控制帧，无法声明封存或回传完成。");
        }
    }
    // A round is pristine only when neither the evidence directory nor any
    // per-round artifact exists. Pairing and automatic ownership recovery both
    // use this single predicate so they cannot disagree about a used run id.
    bool PristineRound(){
        if(D.Exists(RunDir))return false;
        foreach(var ext in new[]{".jsonl",".owner-start.json",".progress.json",".progress.error.json",".finish",".p0.in.json",".p0.out.json",".p0.tmp"})
            if(F.Exists(P.Combine(Plugin,"m56-"+Run["test_run_id"]+ext)))return false;
        return true;
    }
    // The persisted pid belongs to the game, not its Exchange writer. The
    // writer is serialized separately by the role mutex. Unknown inspection
    // must not be treated as proof that a different game has exited.
    static bool? OwnerAlive(Map existing){
        try{
            long pid=UInt(existing["pid"],Int32.MaxValue);
            long started=UInt(existing["started"]);
            if(pid<=0||started<=0)return null;
            Process candidate;
            try{candidate=Process.GetProcessById((int)pid);}catch(ArgumentException){return false;}
            using(candidate){
                if(candidate.HasExited)return false;
                return String.Equals(candidate.ProcessName,"stellaris",StringComparison.OrdinalIgnoreCase)&&
                    candidate.StartTime.ToUniversalTime().Ticks==started;
            }
        }catch(Exception){return null;}
    }
    bool CurrentOwner(Map record){
        Keys(record,new[]{"pid","started","run"});
        return Equals(record["run"],Run["test_run_id"])&&
            UInt(record["pid"],Int32.MaxValue)==ownerPid&&UInt(record["started"])==ownerStarted;
    }
    Map StartupOwner(){
        string stem=P.Combine(Plugin,"m56-"+Run["test_run_id"]);
        string file=stem+".owner-start.json";
        if(!F.Exists(file))return null;
        Require((F.GetAttributes(file)&FileAttributes.ReparsePoint)==0,"linked_startup_record");
        var start=Parse(Read(file,4096));
        Keys(start,new[]{"pid","started_filetime","run"});
        Require(Equal(Object(start["run"]),Run),"startup_identity_mismatch");
        int pid=(int)UInt(start["pid"],Int32.MaxValue);
        long born=DateTime.FromFileTimeUtc(UInt(start["started_filetime"])).Ticks;
        Require(pid>0&&born>0,"startup_process_required");
        return new Map{{"pid",pid},{"started",born},{"run",Run["test_run_id"]}};
    }
    bool FirstWriter(Map start){
        // The DLL opens a CREATE_NEW JSONL and emits progress before launching
        // this helper. Only the matching process can claim that initial pair.
        if(start==null||!CurrentOwner(start)||D.Exists(RunDir))return false;
        string stem=P.Combine(Plugin,"m56-"+Run["test_run_id"]);
        if(!F.Exists(stem+".jsonl")||F.Exists(stem+".finish")||F.Exists(stem+".p0.in.json")||
           (F.GetAttributes(stem+".jsonl")&FileAttributes.ReparsePoint)!=0)return false;
        var h=LoadMap(Plugin,"m56-"+Run["test_run_id"]+".progress");
        if(h!=null&&UInt(CheckHealth(h)["pid"])!=ownerPid)return false;
        return true;
    }
    // Never mix a new game with a previous process, including an unsealed
    // round. Automatic launch (--unified ... --parent) may reclaim only an
    // owner record whose game process is provably gone. Validate the
    // first boot separately from an entirely pristine pairing.
    // Manual resumption may forward that round's original files only.
    void CheckOwner(){
        Require(P0Run,"unified_scope");
        ownerFile=PrivateFile+".owner.json";
        var startup=StartupOwner();
        Map existing=null;
        if(F.Exists(ownerFile)){
            Require((F.GetAttributes(ownerFile)&FileAttributes.ReparsePoint)==0,"linked_round_owner");
            existing=Parse(Read(ownerFile));
            Keys(existing,new[]{"pid","started","run"});
            Require(Equals(existing["run"],Run["test_run_id"]),"round_owner_run_mismatch");
        }
        if(parent==null){
            var declared=startup??existing;
            if(declared==null||OwnerAlive(declared)!=true){
                Require(F.Exists(P.Combine(RunDir,"run.json")),"original_game_or_archive_required");
                if(declared!=null)ownerPid=(int)UInt(declared["pid"],Int32.MaxValue);
                forwardingOnly=true;return;
            }
            manualGame=Process.GetProcessById((int)UInt(declared["pid"],Int32.MaxValue));
            Require(manualGame.Handle!=IntPtr.Zero&&!manualGame.HasExited&&
                manualGame.SessionId==Process.GetCurrentProcess().SessionId&&
                manualGame.StartTime.ToUniversalTime().Ticks==UInt(declared["started"])&&
                String.Equals(manualGame.ProcessName,"stellaris",StringComparison.OrdinalIgnoreCase),"manual_game_changed");
        }
        var game=parent??manualGame;
        Require(!game.HasExited,"game_owner_exited");
        ownerPid=game.Id;
        ownerStarted=game.StartTime.ToUniversalTime().Ticks;
        if(startup!=null)Require(CurrentOwner(startup),"different_startup_process");
        var owner=new Map{{"pid",ownerPid},{"started",ownerStarted},{"run",Run["test_run_id"]}};
        if(existing!=null){
            if(CurrentOwner(existing)){ownerWritten=true;return;}
            bool? alive=OwnerAlive(existing);
            Require(alive.HasValue,"round_owner_liveness_unconfirmed");
            Require(alive==false,"different_game_process_repair_required");
        }
        Require(PristineRound()||FirstWriter(startup),"stale_round_repair_required");
        // Preserve an existing record if atomic replacement fails.
        Save(ownerFile,Encode(owner),true,existing==null);
        ownerWritten=true;
    }
    // Release only our own pristine record while still holding the mutex.
    // Keep a used round's identity for a same-game restart; a different game
    // cannot claim that round even after this writer has exited.
    internal void ReleaseOwner(){
        if(!ownerWritten||ownerFile==null)return;
        try{
            if(!PristineRound()||!F.Exists(ownerFile)||
                (F.GetAttributes(ownerFile)&FileAttributes.ReparsePoint)!=0)return;
            if(CurrentOwner(Parse(Read(ownerFile))))F.Delete(ownerFile);
        }catch(Exception){}
    }
    static Map LoadMap(string dir,string file,bool required=false){
        string path=P.Combine(dir,file+".json");
        if(!F.Exists(path)&&!required)return null;
        Require((F.GetAttributes(path)&FileAttributes.ReparsePoint)==0,"linked_metadata");
        return Parse(Read(path));
    }
    internal void Restore(string input){
        if(P0Run)RestoreControl(input);
        LocalHealth=CheckHealth(LoadMap(input,"capture",offline));
        if(P0Run&&LocalHealth!=null)Source.Local.BindProducer(UInt(LocalHealth["pid"]));
        var seal=LoadMap(input,"seal");
        if(seal!=null){
            DrainExpired=Equals(seal["status"],"timed_out");
            DrainIncomplete=Equals(seal["status"],"incomplete");
            if(seal.ContainsKey("first_error")&&seal["first_error"]!=null)Remember(Token(seal["first_error"]));
            Draining=Equals(seal["status"],"requested");
            if(Draining)sealStart=elapsed.ElapsedMilliseconds;
        }
        if(Role=="Host"){
            Peer=new Store(P.Combine(input,"received"),WithRole(Run,"Peer"),offline);
            Conflict=F.Exists(P.Combine(input,"conflict.json"));
            RemoteHealth=CheckHealth(LoadMap(input,"remote-capture",offline));
            if(P0Run&&RemoteHealth!=null)Peer.BindProducer(UInt(RemoteHealth["pid"]));
            RemoteEnv=LoadMap(input,"remote-environment");
            if(RemoteEnv!=null)ValidateEnvironment(RemoteEnv);
            var prior=LoadMap(input,"transfer",offline);
            if(prior!=null){
                Advertised=Equals(prior["advertised"],-1)?-1:(int)UInt(prior["advertised"],MaxRows);
                Duplicates=(int)UInt(prior["duplicates"],Int32.MaxValue);Gaps=(int)UInt(prior["gaps"],Int32.MaxValue);
                bool complete=(bool)prior["complete"];
                int received=(int)UInt(prior["received"],MaxRows);
                RemotePartial=prior.ContainsKey("partial")&&(bool)prior["partial"];
                RemoteError=prior.ContainsKey("peer_fault")&&(bool)prior["peer_fault"];
                if(offline&&(!complete||received!=Peer.Count||received!=Advertised))replayFailure="transfer_checkpoint_incomplete";
                if(offline&&prior.ContainsKey("local_fault")&&Equals(prior["local_fault"],true))replayFailure="recorded_capture_fault";
                if(complete&&received!=Advertised)throw new InvalidDataException("invalid_transfer_count");
            }
            // remote-capture.json and transfer.json are published separately.
            // A writer that stopped after durably recording a sealed Peer
            // declaration but before its checkpoint must not turn the very
            // next resumed upload into a false sealed_declaration_changed.
            // A sealed declaration fixes Peer's final segment count, so resume
            // from that count while the numbered rows remain replay-safe.
            if(P0Run&&!offline&&SealClaim(RemoteHealth)){
                int projected=(int)UInt(RemoteHealth["projected"],MaxRows);
                Require(Peer.Highest<=projected&&Advertised<=projected,"sealed_segment_count_conflict");
                if(Advertised<projected)Advertised=projected;
            }
        }else{
            var receipt=LoadMap(input,"receipt");
            if(receipt!=null&&receipt.ContainsKey("sealed_ack")){
                int priorCount=(int)UInt(receipt["advertised"],Source.Local.Count);
                int stored=(int)UInt(receipt["host_stored"],priorCount);
                int priorAck=(int)UInt(receipt["acknowledged"],stored);
                Require(receipt["sealed_ack"] is bool&&Equals(receipt["receipt"],"diagnostic_storage_only"),
                    "invalid_storage_receipt");
                acknowledged=priorAck;
                // Resume only the acknowledged prefix. Confirm its last row
                // against Host's actual bytes before advancing a partial upload.
                resumePrefix=priorAck>0&&!offline;
                sealedAck=Equals(receipt["sealed_ack"],true)&&acknowledged==Source.Local.Count&&Healthy(LocalHealth,Source.Local);
                if(P0Run){
                    RemoteHealth=CheckHealth(LoadMap(input,"remote-capture"));
                    hostCaptureVerified=SealClaim(RemoteHealth)&&receipt.ContainsKey("host_capture_verified")&&
                        Equals(receipt["host_capture_verified"],true);
                }
            }
        }
    }

    static string Previous(Map r,string key){
        object v;return r.TryGetValue(key,out v)&&v!=null?Token(v):"unknown";
    }
    static Map PriorEnvironment(Map r,string name){
        if(!r.ContainsKey(name)||r[name]==null)return null;
        var env=Object(Object(r[name])["configured"]);ValidateEnvironment(env);return env;
    }
    // Replay is independent of pairing, the game, pairing secrets and live IPC.
    // Legacy builds only enter the reader. Never give a historical row a current identity.
    internal static Map Recompare(string input,string output){
        input=P.GetFullPath(input).TrimEnd(P.DirectorySeparatorChar);
        output=P.GetFullPath(output).TrimEnd(P.DirectorySeparatorChar);
        Require(D.Exists(input)&&!D.Exists(output)&&!F.Exists(output)&&
            !output.StartsWith(input+P.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase),"use_new_separate_output");
        foreach(var path in new[]{input,output}){
            for(var it=new DirectoryInfo(path);it!=null;it=it.Parent)
                if(it.Exists)Require((it.Attributes&FileAttributes.ReparsePoint)==0,"replay_linked_path");
        }
        D.CreateDirectory(output);
        try{
            var app=new Exchange(input,"Host"){offline=true,Dir=output,Run=LoadMap(input,"run",true)};
            CheckIdentity(app.Run,"Host",true);
            app.Source=new Capture(null,new Store(P.Combine(input,"local"),app.Run,true));
            app.Restore(input);
            var meta=new Map{{"analyzer_build",Build},{"source_build",app.Run["build"]},{"test_run_id",app.Run["test_run_id"]},
                {"input","read_only_numbered_segments"},{"offline",true},{"original_unchanged",true}};
            string report=P.Combine(input,"report.json");
            if(F.Exists(report)){
                Require((F.GetAttributes(report)&FileAttributes.ReparsePoint)==0,"linked_metadata");
                var prior=Object(Json.DeserializeObject(U.GetString(Read(report))));
                Require(Equal(Object(prior["run"]),app.Run),"report_run_mismatch");
                if(app.P0Run){
                    foreach(var key in new[]{"connection","first_error","errors","control_released","release_confirmed","sealed_delivery"})
                        if(prior.ContainsKey(key))app.priorReport[key]=prior[key];
                    if(prior.ContainsKey("control_released")&&!Equals(prior["control_released"],app.p0Released))
                        app.NoteConflict("prior_summary_disagrees_with_frames");
                    meta["original_p0_report"]=app.priorReport;
                }
                meta["original_classification"]=Previous(prior,"classification");
                meta["original_reason"]=Previous(prior,"reason");
                if(Equals(meta["original_classification"],"collection_or_transfer_failure")&&
                    !new[]{"peer_disconnected","waiting_for_peer","connection_timeout"}.Contains((string)meta["original_reason"]))
                    app.replayFailure="prior_capture_or_protocol_fault";
                app.Env=PriorEnvironment(prior,"local_environment");
                app.RemoteEnv=PriorEnvironment(prior,"other_environment")??app.RemoteEnv;
            }
            var dimensions=LoadMap(input,"dimensions");
            if(dimensions!=null){
                meta["original_common_order"]=Previous(dimensions,"common_order");
                meta["original_capture_integrity"]=Previous(dimensions,"capture_integrity");
            }
            var result=app.Report(app.replayFailure,"offline");
            meta["classification"]=result["classification"];meta["reason"]=result["reason"];
            SaveJson(P.Combine(output,"replay.json"),meta);
            return result;
        }catch(Exception e){
            SaveJson(P.Combine(output,"report.json"),new{analyzer_build=Build,classification="collection_or_transfer_failure",
                reason=Reason(e),offline=true,live_verified=false,mp_supported=false});
            throw;
        }
    }

    static void Frame(BinaryWriter w,byte[] bytes){
        Require(bytes.Length>0 && bytes.Length<=MaxConfig,"frame_length");
        w.Write(bytes.Length);w.Write(bytes);w.Flush();
    }
    static byte[] Receive(BinaryReader r,int limit){
        int n=r.ReadInt32();Require(n>0&&n<=limit,"frame_length");
        byte[] bytes=r.ReadBytes(n);Require(bytes.Length==n,"short_frame");return bytes;
    }
    static void Timeout(TcpClient tcp){
        tcp.NoDelay=true;tcp.ReceiveTimeout=5000;tcp.SendTimeout=5000;
    }
    Timer TransferBudget(TcpClient tcp){
        // Socket timeouts apply to one IO call at a time. Shorten the whole
        // batch while waiting for a local drain and resume by numbered ACK.
        long remaining=Draining?DrainLimitMs-(elapsed.ElapsedMilliseconds-sealStart):60000;
        if(P0Run)remaining=Math.Min(remaining,5000);
        if(parentDeadline!=Int64.MaxValue)remaining=Math.Min(remaining,parentDeadline-elapsed.ElapsedMilliseconds);
        return new Timer(delegate {try{tcp.Close();}catch(Exception){}},null,Math.Max(1,(int)remaining),System.Threading.Timeout.Infinite);
    }
    bool P0Run {get{return Run!=null&&Equals(Run["scenario_id"],"P0");}}
    string LiveFile(string suffix){return P.Combine(Plugin,"m56-"+Run["test_run_id"]+".p0."+suffix+".json");}
    // A separate, bounded status frame inside the authenticated exchange.
    // The remote cannot set a filename, execute a method or access the pipe.
    Map StatusFrame(byte[] bytes,bool host){
        Require(bytes.Length<=MaxConfig,"p0_frame_size");
        // Army subreceipts may contain a bounded series of nested tuples.
        // Keep the 32 KiB transport ceiling and the smaller ordinary record
        // grammar, but allow that extra depth only on this control channel.
        var decoder=new JavaScriptSerializer{MaxJsonLength=MaxConfig,RecursionLimit=16};
        var o=Object(decoder.DeserializeObject(U.GetString(bytes)));
        if(o.Count==0)return o;
        var fields="build profile run host members ids epoch turns boot beat echo echo_beat hooks adapters version mask hold release seal interceptions events boundary".Split().ToList();
        if(!offline||o.ContainsKey("site_choices")){
            fields.Add("site_choices");
            Require(o.ContainsKey("site_choices")&&o["site_choices"] is bool,"p0_site_choices");
        }
        if(!offline||o.ContainsKey("action_profiles")){
            fields.Add("action_profiles");
            var profiles=o.ContainsKey("action_profiles")?o["action_profiles"] as object[]:null;
            Require(profiles!=null&&profiles.Length>=ProfilePrefixWords&&profiles.Length<=ProfileWireWords,"p0_action_profiles");
            foreach(var bits in profiles)UInt(bits,UInt32.MaxValue);
        }
        Keys(o,fields);
        var turns=o["turns"] as object[];
        var events=o["events"] as object[];
        Require(turns!=null&&turns.Length<=12&&events!=null&&events.Length<=32,"p0_frame_arrays");
        foreach(var row in turns){
            var turn=row as object[];
            Require(turn!=null&&turn.Length==11,"p0_turn_tuple");
            foreach(var word in turn)UInt(word,UInt32.MaxValue);
        }
        Require(Equals(o["run"],Run["test_run_id"])&&Equals(o["host"],host)&&Equals(o["build"],offline?Run["build"]:Build)&&
            Equals(o["profile"],"4.6.2-6B12A621")&&o["seal"] is bool,"p0_invalid_scope");
        var ids=o["ids"] as object[];
        var members=o["members"] as object[];
        Require(ids!=null&&ids.Length==3&&UInt(ids[0])==UInt(Run["a"])&&UInt(ids[1])==UInt(Run["b"])&&
            UInt(ids[2])==UInt(Run["c"])&&members!=null&&members.Length==2&&
            UInt(members[0],4294967294L)!=UInt(members[1],4294967294L),"p0_invalid_roster");
        var b=Object(o["boundary"]);
        Keys(b,"scope phase revoked effective_turn release_turn applied_turn released_turn tail_turn witness".Split());
        Require(b["revoked"] is bool&&(Equals(b["scope"],"domains")||Equals(b["scope"],"full_strategy")),"p0_control_scope");
        foreach(var k in new[]{"effective_turn","release_turn","applied_turn","released_turn","tail_turn"})UInt(b[k],Int32.MaxValue);
        UInt(b["phase"],6);UInt(o["hooks"],7);UInt(o["adapters"],0xffffffff);
        var mask=UInt(o["mask"],7);
        Require(mask<=3||mask==7&&Equals(b["scope"],"full_strategy"),"p0_invalid_mask");
        if(Equals(b["scope"],"full_strategy")){
            Require((mask==0||mask==7)&&UInt(b["phase"])>0,"p0_strategy_boundary");
            if(UInt(b["phase"])==5){
                var proof=b["witness"] as object[];
                Require(proof!=null&&proof.Length==11&&UInt(proof[10])>0&&
                    UInt(proof[10])==(UInt(b["released_turn"])>0?UInt(b["released_turn"]):UInt(b["applied_turn"])),"p0_native_witness");
                foreach(var word in proof)UInt(word,UInt32.MaxValue);
            }
            Require(UInt(b["tail_turn"])==0||UInt(b["phase"])==5&&UInt(b["released_turn"])>0&&
                UInt(b["released_turn"])==UInt(b["release_turn"])&&UInt(b["tail_turn"])>=UInt(b["released_turn"])+2,
                "p0_tail_out_of_order");
            if(mask==7)Require(UInt(b["applied_turn"])==UInt(b["effective_turn"]),"p0_strategy_not_applied");
        }
        UInt(o["version"],UInt32.MaxValue);UInt(o["echo_beat"]);
        Require(UInt(o["beat"])>0&&UInt(o["epoch"])>0,"p0_frame_identity");
        Token(o["boot"]);if(!Equals(o["echo"],""))Token(o["echo"]);
        if(!Equals(o["hold"],""))Token(o["hold"]);
        if(!Equals(o["release"],""))Token(o["release"]);
        return o;
    }
    static bool SameReleaseBoundary(Map a,Map b){
        if(!Equals(a["scope"],b["scope"]))return false;
        if(Equals(a["scope"],"domains"))return true;
        foreach(var k in a.Keys)if(k!="tail_turn"&&k!="witness"&&!Equals(a[k],b[k]))return false;
        if(!(a["witness"] is object[])||!(b["witness"] is object[])||
           !((object[])a["witness"]).SequenceEqual((object[])b["witness"]))return false;
        return UInt(a["phase"])==5&&UInt(a["release_turn"])>0&&UInt(a["released_turn"])==UInt(a["release_turn"]);
    }
    // An absent live frame (e.g. owner exit) says nothing about a release.
    // Only a matching, independently recorded pair may establish one. A new
    // version makes older confirmations historical, never current authority.
    sealed class PairObservation {
        internal byte[] Local,Remote;
        internal Map L,R;
        internal long Version;
        internal bool Released,Seal,Fresh;
    }
    bool p0Seal,p0Released,localFrame,remoteFrame;
    long activeVersion;
    readonly Map priorReport=new Map();
    readonly List<string> conflicts=new List<string>();
    readonly SortedDictionary<long,Map> releases=new SortedDictionary<long,Map>();
    void NoteConflict(string message){
        if(conflicts.Count<16&&!conflicts.Contains(message))conflicts.Add(message);
    }
    PairObservation Observe(byte[] local,byte[] remote,Map l,Map r){
        var pair=new PairObservation{Local=local,Remote=remote,L=l,R=r,
            Version=Math.Max(l.Count==0?0:UInt(l["version"]),r.Count==0?0:UInt(r["version"]))};
        if(l.Count==0||r.Count==0)return pair;
        var a=Object(l["boundary"]);var b=Object(r["boundary"]);
        bool strategic=Equals(a["scope"],"full_strategy");
        pair.Released=UInt(l["version"])==UInt(r["version"])&&pair.Version>0&&
            UInt(l["mask"])==0&&UInt(r["mask"])==0&&SameReleaseBoundary(a,b)&&
            (!strategic||pair.Version%2==0&&UInt(a["applied_turn"])>0&&UInt(a["applied_turn"])==UInt(a["effective_turn"])&&
                UInt(a["released_turn"])>UInt(a["applied_turn"]))&&
            ((object[])l["members"]).SequenceEqual((object[])r["members"])&&
            Equals(l["boot"],r["echo"])&&Equals(r["boot"],l["echo"])&&
            UInt(l["echo_beat"])>0&&UInt(r["echo_beat"])>0&&
            Equals(l["hold"],r["hold"])&&!Equals(l["hold"],"")&&
            Equals(l["release"],r["release"])&&!Equals(l["release"],"")&&!Equals(l["hold"],l["release"]);
        pair.Seal=pair.Released&&Equals(l["seal"],true)&&Equals(r["seal"],true)&&
            (!strategic||UInt(a["tail_turn"])>0&&UInt(a["tail_turn"])==UInt(b["tail_turn"]));
        return pair;
    }
    static string ReleaseName(long version){return "control-v"+version.ToString(CultureInfo.InvariantCulture);}
    void RecordPair(PairObservation p,bool persist){
        if(p.L.Count==0&&p.R.Count==0){localFrame=remoteFrame=p0Seal=false;return;}
        if(p.Version<activeVersion){NoteConflict("control_version_regressed");p0Seal=false;return;}
        activeVersion=p.Version;localFrame=p.L.Count!=0;remoteFrame=p.R.Count!=0;
        if(persist){
            if(localFrame)Snapshot("p0-local",p.Local);
            if(remoteFrame)Snapshot("p0-remote",p.Remote);
        }
        if(p.Released){
            Map host=Role=="Host"?p.L:p.R,peer=Role=="Host"?p.R:p.L;
            var boundary=Object(host["boundary"]);
            var proof=new Map{{"version",p.Version},{"hold",host["hold"]},{"release",host["release"]},
                {"host_boot",host["boot"]},{"peer_boot",peer["boot"]},{"host_epoch",host["epoch"]},{"peer_epoch",peer["epoch"]},
                {"members",host["members"]},{"scope",boundary["scope"]},{"applied_turn",boundary["applied_turn"]},
                {"released_turn",boundary["released_turn"]},{"host_mask",host["mask"]},{"peer_mask",peer["mask"]},
                {"witness",boundary["witness"]}};
            Map known;
            if(releases.TryGetValue(p.Version,out known)){
                if(!Encode(known).SequenceEqual(Encode(proof))){
                    NoteConflict("release_identity_changed_v"+p.Version);p0Released=false;p0Seal=false;return;
                }
            }else{
                releases.Add(p.Version,proof);
                if(persist&&!diagnosticsUnavailable)pendingArchives[p.Version]=p;
            }
        }
        p0Released=releases.ContainsKey(activeVersion);
        // An old release is historical evidence only. A conflicting current
        // observation cannot trigger a new seal or imply release of a new Hold.
        if(p0Released&&!p.Released&&(localFrame&&UInt(p.L["version"])==activeVersion&&
            !MatchesRelease(p.L)||remoteFrame&&UInt(p.R["version"])==activeVersion&&!MatchesRelease(p.R))){
            NoteConflict("release_frame_conflict_v"+activeVersion);p0Released=false;
        }
        p0Seal=p0Released&&p.Seal&&persist&&p.Fresh;
    }
    bool MatchesRelease(Map frame){
        var proof=releases[activeVersion];
        var boundary=Object(frame["boundary"]);
        string role=Equals(frame["host"],true)?"host":"peer";
        return UInt(frame["mask"])==0&&Equals(proof["hold"],frame["hold"])&&Equals(proof["release"],frame["release"])&&
            Equals(proof["scope"],boundary["scope"])&&Equals(proof["applied_turn"],boundary["applied_turn"])&&
            Equals(proof["released_turn"],boundary["released_turn"])&&
            Encode(proof["witness"]).SequenceEqual(Encode(boundary["witness"]))&&
            ((object[])proof["members"]).SequenceEqual((object[])frame["members"])&&
            Equals(proof[role+"_epoch"],frame["epoch"])&&Equals(proof[role+"_boot"],frame["boot"]);
    }
    readonly Dictionary<long,PairObservation> pendingArchives=new Dictionary<long,PairObservation>();
    readonly HashSet<long> archiveConflicts=new HashSet<long>();
    readonly HashSet<long> archivedReleases=new HashSet<long>();
    bool ExistingHalf(string stem,Map observed,bool host){
        if(!F.Exists(P.Combine(Dir,stem+".json")))return false;
        var saved=StatusFrame(StoredFrame(Dir,stem),host);
        Require(saved.Count>0,"empty_release_archive");
        foreach(string key in new[]{"build","profile","run","host","epoch","boot","echo","version","mask","hold","release"})
            Require(Equals(saved[key],observed[key]),"different_release_archive");
        foreach(string key in new[]{"members","ids","site_choices","action_profiles"})
            Require(Encode(saved[key]).SequenceEqual(Encode(observed[key])),"different_release_binding");
        Require(UInt(saved["echo_beat"])>0&&SameReleaseBoundary(Object(saved["boundary"]),Object(observed["boundary"])),
            "different_release_witness");
        return true;
    }
    void ArchiveReleases(){
        foreach(var entry in pendingArchives.ToArray()){
            if(archiveConflicts.Contains(entry.Key))continue;
            string name=ReleaseName(entry.Key);
            try{
                // A completed half is immutable. Compare both sides before
                // filling a missing one. Beats can legitimately have advanced.
                var left=ExistingHalf(name+"-local",entry.Value.L,Role=="Host");
                var right=ExistingHalf(name+"-remote",entry.Value.R,Role!="Host");
                if((left||Snapshot(name+"-local",entry.Value.Local,true))&&
                   (right||Snapshot(name+"-remote",entry.Value.Remote,true))){
                    archivedReleases.Add(entry.Key);pendingArchives.Remove(entry.Key);
                }
            }catch(Exception e){
                if(Sharing(e))continue;
                archiveConflicts.Add(entry.Key);
                NoteConflict("immutable_release_conflict_v"+entry.Key);
            }
        }
    }
    byte[] StoredFrame(string folder,string name){
        string path=P.Combine(folder,name+".json");
        if(!F.Exists(path))return U.GetBytes("{}");
        Require((F.GetAttributes(path)&FileAttributes.ReparsePoint)==0,"linked_metadata");
        return ReadShared(path);
    }
    byte[] ReadLiveSnapshot(string input,string name,bool host,out Map frame){
        try{
            var bytes=StoredFrame(input,name);
            frame=StatusFrame(bytes,host);return bytes;
        }catch(Exception e){
            NoteConflict(name+"_invalid_"+e.GetType().Name);
            frame=new Map();return U.GetBytes("{}");
        }
    }
    void RestoreControl(string input){
        if(!D.Exists(input))return;
        var versions=new SortedSet<long>();
        foreach(var file in D.EnumerateFiles(input,"control-v*.json")){
            var m=Regex.Match(P.GetFileName(file),@"^control-v([0-9]{1,10})-(local|remote)\.json$");
            if(m.Success)versions.Add(Int64.Parse(m.Groups[1].Value,CultureInfo.InvariantCulture));
        }
        foreach(long version in versions.Concat(new long[]{-1})){
            string stem=version<0?"p0":ReleaseName(version);
            try{
                Map left,right;
                // Parse independently: a valid newer Hold observed on either
                // side supersedes history even if its peer's file is broken.
                var local=ReadLiveSnapshot(input,stem+"-local",Role=="Host",out left);
                var remote=ReadLiveSnapshot(input,stem+"-remote",Role!="Host",out right);
                var p=Observe(local,remote,left,right);
                if(version>=0&&(!p.Released||p.Version!=version)){NoteConflict("invalid_release_pair_v"+version);continue;}
                if(!offline){
                    // A reconnect may advance a beat, but never change the
                    // recorded process, native epoch, members or target.
                    bool validLeft=SeedFrame(left,true,local),validRight=SeedFrame(right,false,remote);
                    if(!validLeft||!validRight){
                        bindingConflict=true;
                        NoteConflict("restored_control_identity_mismatch");
                        continue;
                    }
                }
                if(version<0&&p.L.Count!=0&&p.R.Count!=0&&!p.Released&&
                    (!Equals(p.L["release"],"")||!Equals(p.R["release"],"")))NoteConflict("release_not_jointly_confirmed");
                RecordPair(p,false);
                if(version>=0)archivedReleases.Add(version);
                // versions enumerates files, including a half-written archive
                // left by a crash between its two durable snapshots. Only a
                // validated archive pair proves completion. Rebuild a missing
                // half only when the retained one matches the live pair.
                if(version<0&&p.Released&&!offline&&!archivedReleases.Contains(p.Version))pendingArchives[p.Version]=p;
            }catch(Exception e){
                NoteConflict(stem+"_invalid_"+e.GetType().Name);
                if(version<0){
                    // A corrupt live snapshot does not itself refute a
                    // validated archive. Neither source authorizes writes.
                    localFrame=remoteFrame=p0Seal=false;
                    p0Released=releases.ContainsKey(activeVersion);
                }
            }
        }
    }
    long lastControlWrite=-1;
    // Track sharing violations separately for the live heartbeat and
    // replaceable diagnostic snapshots. Never retry by replaying an order.
    sealed class Publication {
        internal long count,at;
        internal string step;
        internal int code;
        internal bool pending;
        internal void Failed(string name,Exception e){
            if(count++==0){step=name;at=elapsed.ElapsedMilliseconds;code=e.HResult&65535;}
            pending=true;
        }
        internal object Status(){
            return new{failures=count,first_step=step,first_win32=code,first_elapsed_ms=at,pending=pending,recovered=count>0&&!pending};
        }
    }
    readonly Publication heartbeatIO=new Publication();
    readonly Dictionary<string,Publication> snapshots=new Dictionary<string,Publication>();
    bool Snapshot(string name,byte[] bytes,bool exclusive=false){
        if(diagnosticsUnavailable)return false;
        Publication entry;
        if(!snapshots.TryGetValue(name,out entry))snapshots.Add(name,entry=new Publication());
        try{Save(P.Combine(Dir,name+".json"),bytes,true,exclusive);entry.pending=false;return true;}
        catch(Exception e){
            if(!Sharing(e)&&(!P0Run||offline||(!(e is IOException)&&!(e is UnauthorizedAccessException))))throw;
            entry.Failed(name,e);return false;
        }
    }
    // Dedicated P0 TLS connection. No capture, ACK, snapshot or report work
    // runs here. Only immutable observations cross into the diagnostic loop.
    readonly object observationGate=new object();
    PairObservation latestObservation;
    readonly Queue<PairObservation> confirmedObservations=new Queue<PairObservation>();
    long lastQueuedRelease=-1;
    long heartbeatCount,heartbeatDuplicates,lastPulse=-1,maxPulseGap,controlConnections;
    long rejectedBeats,lastRemoteBeat,lastLocalBeat;
    string remoteBoot,localBoot;
    byte[] localSnapshot,remoteSnapshot;
    long remoteEpoch,localEpoch;
    long remoteEchoBeat,localEchoBeat,lastRemoteAdvance=-1,lastLocalAdvance=-1;
    long localChallenge,remoteChallenge;
    object[] controlMembers;
    volatile bool bindingConflict;
    bool restoredBeats;
    volatile string controlError;
    string firstControlError;
    byte[] published;
    // Timestamps from different hosts are incomparable. Keep high-water
    // marks per original boot/epoch even across TLS reconnects.
    bool SeedFrame(Map f,bool local,byte[] bytes){
        if(f.Count==0)return true;
        var prev=local?lastLocalBeat:lastRemoteBeat;
        if(UInt(f["beat"])<prev){
            // A replaceable live file may be older than the last immutable
            // proof if the writer stopped between file publications.
            return Equals(f["boot"],local?localBoot:remoteBoot)&&
                UInt(f["epoch"])==(local?localEpoch:remoteEpoch)&&
                ((object[])f["members"]).SequenceEqual(controlMembers);
        }
        restoredBeats=true;
        return TrackFrame(f,local,bytes,true);
    }
    bool TrackFrame(Map f,bool local,byte[] bytes,bool restored=false){
        if(f.Count==0)return true;
        var boot=(string)f["boot"];
        var beat=UInt(f["beat"]);var epoch=UInt(f["epoch"]);
        var prev=local?lastLocalBeat:lastRemoteBeat;
        var seen=local?localBoot:remoteBoot;
        var members=(object[])f["members"];
        if((local&&ownerPid>0&&!boot.StartsWith(ownerPid.ToString(CultureInfo.InvariantCulture)+"-",StringComparison.Ordinal))||
            (controlMembers!=null&&!controlMembers.SequenceEqual(members))){
            rejectedBeats++;return false;
        }
        if(seen!=null&&(seen!=boot||epoch!=(local?localEpoch:remoteEpoch)||beat<prev||
            beat==prev&&!(local?localSnapshot:remoteSnapshot).SequenceEqual(bytes))){
            rejectedBeats++;return false;
        }
        if(controlMembers==null)controlMembers=members;
        if(local){
            localSnapshot=bytes;
            localBoot=boot;localEpoch=epoch;lastLocalBeat=beat;localEchoBeat=UInt(f["echo_beat"]);
            if(!restored&&beat>prev)lastLocalAdvance=elapsed.ElapsedMilliseconds;
        }else{
            remoteSnapshot=bytes;
            remoteBoot=boot;remoteEpoch=epoch;lastRemoteBeat=beat;remoteEchoBeat=UInt(f["echo_beat"]);
            if(!restored&&beat>prev)lastRemoteAdvance=elapsed.ElapsedMilliseconds;
        }
        return true;
    }
    bool RecentAdvances(){
        long now=elapsed.ElapsedMilliseconds;
        return !offline&&!forwardingOnly&&!bindingConflict&&controlError==null&&activeControl!=null&&
            lastLocalAdvance>=0&&lastRemoteAdvance>=0&&now-lastLocalAdvance<6500&&now-lastRemoteAdvance<6500&&
            localEchoBeat>remoteChallenge&&remoteEchoBeat>localChallenge&&
            localEchoBeat<=lastRemoteBeat&&remoteEchoBeat<=lastLocalBeat;
    }
    void StateExchange(BinaryReader reader,BinaryWriter writer,bool host){
        // Host samples after receiving the request so that the wait for Peer
        // never ages a Host beat before it is sent.
        byte[] remote=host?Receive(reader,MaxConfig):null;
        if(!ControlRunning())throw new EndOfStreamException();
        byte[] local;
        try{local=ReadShared(LiveFile("out"));}
        catch(FileNotFoundException){local=U.GetBytes("{}");}
        catch(Exception e){heartbeatIO.Failed("read_p0_out",e);throw;}
        var l=StatusFrame(local,host);
        bool validLocal=TrackFrame(l,true,local);
        Frame(writer,validLocal?local:U.GetBytes("{}"));
        if(!host)remote=Receive(reader,MaxConfig);
        var r=StatusFrame(remote,!host);
        if(!validLocal||!TrackFrame(r,false,remote))return;
        var p=validLocal?Observe(local,remote,l,r):null;
        if(!ControlRunning())throw new EndOfStreamException();
        if(r.Count>0){
            // Never synthesize or refresh a remote beat. Duplicate delivery
            // need not replace the DLL's input or advance control_file_age.
            if(published==null||!published.SequenceEqual(remote)){
                try{Save(LiveFile("in"),remote,false);published=remote;heartbeatIO.pending=false;lastControlWrite=elapsed.ElapsedMilliseconds;}
                catch(Exception e){heartbeatIO.Failed("replace_p0_in",e);throw;}
            }else heartbeatDuplicates++;
        }
        long now=elapsed.ElapsedMilliseconds;
        if(lastPulse>=0)maxPulseGap=Math.Max(maxPulseGap,now-lastPulse);
        lastPulse=now;heartbeatCount++;controlError=null;
        if(p==null)return;
        p.Fresh=l.Count>0&&r.Count>0&&RecentAdvances()&&Equals(l["boot"],r["echo"])&&Equals(r["boot"],l["echo"]);
        lock(observationGate){
            if(p.Released&&p.Version>lastQueuedRelease){
                confirmedObservations.Enqueue(p);lastQueuedRelease=p.Version;
            }
            latestObservation=p;
        }
    }
    PairObservation lastSnapshot;
    void FlushControl(){
        if(!P0Run||offline||diagnosticsUnavailable)return;
        PairObservation latest;
        PairObservation[] confirmed;
        lock(observationGate){
            confirmed=confirmedObservations.ToArray();confirmedObservations.Clear();
            latest=latestObservation;latestObservation=null;
        }
        foreach(var p in confirmed)if(p!=latest)RecordPair(p,true);
        if(latest!=null){
            bool same=lastSnapshot!=null&&lastSnapshot.Fresh==latest.Fresh&&
                lastSnapshot.Local.SequenceEqual(latest.Local)&&lastSnapshot.Remote.SequenceEqual(latest.Remote);
            if(!same||snapshots.Any(e=>e.Key.StartsWith("p0-")&&e.Value.pending))RecordPair(latest,true);
            lastSnapshot=latest;
        }
        ArchiveReleases();
    }
    void CaptureExchange(BinaryReader reader,BinaryWriter writer,bool host){
        if(!P0Run)return;
        if(host){
            // Give Peer a declaration of Host integrity independently of
            // receipt of Peer bytes. A storage ACK alone cannot seal both.
            Frame(writer,Encode(new{capture=LocalHealth,verified=!diagnosticsUnavailable&&!hostFault&&!DrainExpired&&!DrainIncomplete&&
                !Source.Partial&&Healthy(LocalHealth,Source.Local),fault=diagnosticsUnavailable||hostFault||DrainExpired||DrainIncomplete}));
        }else{
            var hostState=Parse(Receive(reader,MaxConfig));Keys(hostState,new[]{"capture","verified","fault"});
            var current=CheckHealth(hostState["capture"]);
            if(SealClaim(RemoteHealth))
                Require(current!=null&&Equal(RemoteHealth,current),"sealed_host_declaration_changed");
            if(RemoteHealth!=null&&current!=null)
                Require(UInt(RemoteHealth["pid"])==UInt(current["pid"]),"host_producer_changed");
            RemoteHealth=current;
            RemoteError=(bool)hostState["fault"];
            hostCaptureVerified=(bool)hostState["verified"]&&SealClaim(RemoteHealth)&&!RemoteError;
            ObserveFailure(RemoteHealth,true);
            if(RemoteHealth!=null)Snapshot("remote-capture",Encode(RemoteHealth));
        }
    }
    // Both connections use the same listener, pinned server, token and exact
    // round. This avoids a second inbound port and keeps TLS/authentication
    // off the game's control and evidence-writing paths.
    sealed class Session : IDisposable {
        internal TcpClient Tcp;
        internal SslStream Ssl;
        internal BinaryReader Reader;
        internal BinaryWriter Writer;
        internal Timer Budget;
        internal Map Header;
        internal void Ready(){
            Reader=new BinaryReader(Ssl);Writer=new BinaryWriter(Ssl);
        }
        public void Dispose(){
            if(Budget!=null)Budget.Dispose();
            try{if(Ssl!=null)Ssl.Dispose();}finally{if(Tcp!=null)Tcp.Close();}
        }
    }
    Session Accept(TcpClient tcp){
        var s=new Session{Tcp=tcp};
        try{
            Timeout(tcp);
            s.Budget=TransferBudget(tcp);
            s.Ssl=new SslStream(tcp.GetStream(),false);
            s.Ssl.AuthenticateAsServer(Cert,false,SslProtocols.Tls12,false);
            s.Ready();
            var header=s.Header=Parse(Receive(s.Reader,MaxConfig));
            bool control=P0Run&&header.ContainsKey("control")&&Equals(header["control"],true);
            Keys(header,control?new[]{"run","token","control"}:new[]{"run","token","env","count","partial","fault","capture"});
            Require(Equals(header["token"],Ticket["token"]),"unpaired_sender");
            Require(Equal(Object(header["run"]),WithRole(Run,"Peer")),"wrong_session");
            return s;
        }catch{s.Dispose();throw;}
    }
    Session Connect(bool control){
        var tcp=new TcpClient();var s=new Session{Tcp=tcp};
        try{
            s.Budget=TransferBudget(tcp);
            var connection=tcp.BeginConnect((string)Ticket["endpoint"],(int)Ticket["port"],null,null);
            using(connection.AsyncWaitHandle)Require(connection.AsyncWaitHandle.WaitOne(5000),"connect_timeout");
            tcp.EndConnect(connection);Timeout(tcp);
            s.Ssl=new SslStream(tcp.GetStream(),false,(sender,cert,chain,err)=>{
                if(cert==null||!cert.GetPublicKey().SequenceEqual(Convert.FromBase64String((string)Ticket["key"])))return false;
                using(var x=new X509Certificate2(cert)){
                    var now=DateTime.UtcNow;
                    return x.NotBefore.ToUniversalTime()<=now&&x.NotAfter.ToUniversalTime()>=now;
                }
            });
            s.Ssl.AuthenticateAsClient("M56",null,SslProtocols.Tls12,false);
            s.Ready();
            if(control)Frame(s.Writer,Encode(new{run=Run,token=Ticket["token"],control=true}));
            return s;
        }catch{s.Dispose();throw;}
    }
    Thread dispatcher,controlWorker;
    volatile bool closing;
    volatile TcpClient activeControl,authenticating;
    Session pendingDiagnostic;
    volatile string acceptError;
    bool ControlRunning(){
        return !closing&&!stop&&!forwardingOnly&&!bindingConflict&&(parent==null||!parent.HasExited)&&
            (manualGame==null||!manualGame.HasExited)&&Equal(Parse(Read(RunFile)),Run);
    }
    void ControlPump(Session s,bool host){
        using(s){
            if(!ControlRunning())return;
            // Every new TLS stream must demonstrate advances from both
            // original writers before a control seal can request a drain.
            localChallenge=lastLocalBeat;remoteChallenge=lastRemoteBeat;
            lastLocalAdvance=lastRemoteAdvance=-1;
            activeControl=s.Tcp;
            try{
                // The handshake timer bounds setup only. The persistent socket
                // retains the original per-read and write timeouts.
                s.Budget.Dispose();s.Budget=null;controlConnections++;
                while(!closing&&!stop){
                    StateExchange(s.Reader,s.Writer,host);
                    if(!host)Thread.Sleep(150);
                }
            }finally{activeControl=null;}
        }
    }
    void ControlFailed(Exception e){
        if(closing||stop)return;
        controlError=Reason(e);
        if(firstControlError==null)firstControlError=controlError;
    }
    void PeerControl(){
        while(!closing&&!stop){
            try{
                if(!ControlRunning())break;
                ControlPump(Connect(true),false);
            }catch(Exception e){ControlFailed(e);}
            if(!closing)Thread.Sleep(250);
        }
    }
    void AcceptConnections(TcpListener listener){
        while(!closing&&!stop){
            Session s=null;
            try{
                authenticating=listener.AcceptTcpClient();
                s=Accept(authenticating);authenticating=null;
                if(closing)break;
                if(s.Header.ContainsKey("control")){
                    if(forwardingOnly||bindingConflict)continue;
                    Require(controlWorker==null||!controlWorker.IsAlive,"parallel_control_stream");
                    var channel=s;
                    controlWorker=new Thread(new ThreadStart(delegate {
                        try{ControlPump(channel,true);}catch(Exception e){ControlFailed(e);}
                    })){IsBackground=true};
                    controlWorker.Start();s=null;
                }else{
                    Require(Interlocked.CompareExchange(ref pendingDiagnostic,s,null)==null,"diagnostic_busy");
                    s=null;
                }
            }catch(Exception e){if(!closing)acceptError=Reason(e);}
            finally{
                authenticating=null;if(s!=null)try{s.Dispose();}catch(Exception e){if(!closing)acceptError=Reason(e);}
            }
        }
    }
    void StartPumps(TcpListener listener){
        if(!P0Run)return;
        dispatcher=new Thread(new ThreadStart(delegate {
            if(listener!=null)AcceptConnections(listener);else PeerControl();
        })){IsBackground=true};
        dispatcher.Start();
    }
    void ShutdownPumps(TcpListener listener){
        closing=true;
        if(listener!=null)listener.Stop();
        if(dispatcher==null)return;
        var pending=authenticating;if(pending!=null)pending.Close();
        var active=activeControl;if(active!=null)active.Close();
        dispatcher.Join(PumpShutdownMs);
        active=activeControl;if(active!=null)active.Close();
        if(controlWorker!=null)controlWorker.Join(PumpShutdownMs);
        var leftover=Interlocked.Exchange(ref pendingDiagnostic,null);
        if(leftover!=null)leftover.Dispose();
        FlushControl();
    }
    internal void Serve(TcpClient tcp){
        using(var s=Accept(tcp))ServeDiagnostics(s);
    }
    void ServeDiagnostics(Session s){
            var r=s.Reader;var w=s.Writer;var header=s.Header;
            CaptureExchange(r,w,true);
            if(P0Run&&(diagnosticsUnavailable||Equals(header["count"],-1))){
                RemoteError=Equals(header["count"],-1);w.Write(-1);w.Flush();return;
            }
            var env=Object(header["env"]);ValidateEnvironment(env);
            if(RemoteEnv==null || !Equal(RemoteEnv,env))SaveJson(P.Combine(Dir,"remote-environment.json"),env);
            RemoteEnv=env;
            int count=(int)UInt(header["count"],MaxRows);
            var remote=CheckHealth(header["capture"]);
            if(P0Run&&remote!=null)Peer.BindProducer(UInt(remote["pid"]));
            if(SealClaim(RemoteHealth)&&(remote==null||!Equal(remote,RemoteHealth)||count!=Advertised)){
                Conflict=true;
                SaveJson(P.Combine(Dir,"conflict.json"),new{reason="sealed_declaration_changed"});
                throw new InvalidDataException("sealed_declaration_changed");
            }
            Require(count>=Math.Max(Peer.Highest,Advertised),"advertised_count_decreased");
            Advertised=count;RemoteHealth=remote;
            ObserveFailure(RemoteHealth,true);
            if(RemoteHealth!=null)Snapshot("remote-capture",Encode(RemoteHealth));
            RemotePartial=(bool)header["partial"];RemoteError=(bool)header["fault"];
            Checkpoint();
            w.Write(Peer.Count+1);w.Flush();
            // Bound each batch; a stalled Peer cannot monopolize disk or memory.
            int limit=P0Run?32:256;
            for(int i=0;i<=limit;i++){
                int n=r.ReadInt32();
                if(n==0){
                    w.Write(Peer.Count);w.Flush();return;
                }
                Require(i<limit && n<=Advertised,"sequence_range");
                byte[] bytes=Receive(r,MaxRow);
                string status;
                try {status=Peer.Append(n,bytes);}
                catch(InvalidDataException ex){
                    if(ex.Message=="segment_conflict"){
                        Conflict=true;SaveJson(P.Combine(Dir,"conflict.json"),new{number=n,reason="segment_conflict"});
                    }
                    throw;
                }
                if(status=="gap")Gaps++;
                if(status=="duplicate")Duplicates++;
                // This ACK certifies storage only; it is not game acceptance.
                Frame(w,Encode(new{segment=n,stored=Peer.Count,receipt=status}));
            }
            throw new InvalidDataException("batch_limit");
    }
    void Checkpoint(bool fault=false){
        SaveJson(P.Combine(Dir,"transfer.json"),new{advertised=Advertised,received=Peer.Count,duplicates=Duplicates,gaps=Gaps,
            transport_complete=Advertised>0&&Advertised==Peer.Count&&Peer.Highest==Peer.Count&&!Conflict,
            complete=Advertised>0&&Advertised==Peer.Count&&Peer.Highest==Peer.Count&&!RemotePartial&&!RemoteError&&!Conflict,
            partial=RemotePartial,peer_fault=RemoteError,local_fault=fault,
            sealed_count=SealClaim(RemoteHealth)?RemoteHealth["projected"]:null});
    }
    int acknowledged;
    bool sealedAck,resumePrefix;
    internal void Upload(bool fault){
        using(var s=Connect(false)){
                var w=s.Writer;var r=s.Reader;
                var source=diagnosticsUnavailable?null:Source.Local;
                Frame(w,Encode(new{run=Run,token=Ticket["token"],env=Env,
                    count=source==null?-1:source.Count,partial=source==null||Source.Partial,
                    fault=fault||diagnosticsUnavailable,capture=LocalHealth}));
                CaptureExchange(r,w,false);
                int expected=r.ReadInt32();
                if(P0Run&&expected==-1){RemoteError=true;return;}
                Require(source!=null,"diagnostic_resume_not_supported");
                Require(expected>0&&expected<=source.Count+1,"invalid_resume_point");
                if(expected<=acknowledged){
                    // Host is missing bytes once acknowledged. Clear the
                    // previous claim before any upload that could fail.
                    acknowledged=expected-1;sealedAck=false;
                }
                // Replay the previous unacknowledged segment; the Host compares bytes.
                int first=Math.Min(acknowledged+1,expected);
                if(resumePrefix&&acknowledged>0)first=acknowledged;
                int limit=P0Run?32:256;
                long until=elapsed.ElapsedMilliseconds+900;
                for(int n=first;n<=source.Count&&n<first+limit&&(!P0Run||n==first||elapsed.ElapsedMilliseconds<until);n++){
                    w.Write(n);Frame(w,source.Get(n));
                    var ack=Parse(Receive(r,1024));
                    Require(UInt(ack["segment"])==n && UInt(ack["stored"])>=n &&
                        ((string)ack["receipt"]=="persisted"||(string)ack["receipt"]=="duplicate"),"segment_not_persisted");
                    acknowledged=n;resumePrefix=false;
                }
                w.Write(0);w.Flush();
                int stored=r.ReadInt32();
                Require(stored>=acknowledged && stored<=source.Count,"invalid_receipt");
                SaveJson(P.Combine(Dir,"receipt.json"),new{acknowledged=acknowledged,advertised=source.Count,
                    host_stored=stored,host_capture_verified=hostCaptureVerified,
                    sealed_ack=!fault&&!Source.Partial&&Healthy(LocalHealth,source)&&acknowledged==source.Count,
                    receipt="diagnostic_storage_only"});
                sealedAck=!fault&&!Source.Partial&&Healthy(LocalHealth,source)&&acknowledged==source.Count;
        }
    }
    // Readiness of this diagnostic sample only. This object has no command
    // channel and cannot alter a run, grant authority, or promote Compare.
    static bool FixedScene(Map run){
        return Equals(run["scenario_id"],"S1")&&Equals(run["a"],0)&&Equals(run["b"],1)&&Equals(run["c"],2);
    }
    static long Number(Map row,string key){
        object v=row==null?null:Field(row,key);
        return v is int||v is long?Convert.ToInt64(v):-1;
    }
    static string Word(Map row,string key){
        return row==null?"missing":Convert.ToString(Field(row,key)??"missing");
    }
    static bool ReadyRow(Map r){
        return Native(r)&&HasRoster(r)&&ExpectedControllers(r)&&Equals(Field(r,"qualification_state"),"active")&&
            Equals(Field(r,"read_revoked"),false)&&Number(r,"session_epoch")>0&&Number(r,"local_generation")>0;
    }
    internal sealed class SideCheck {
        public readonly string Update,Dispatch,Source,Reason,Install,Callback,Checks,Grant;
        public readonly long Calls,Passes,DispatchCalls,DispatchPasses,Budget,Filtered;
        public readonly bool Activated,HasTick,Revoked,InstallFailed,NoProgress;
        public readonly Map Anchor;
        public SideCheck(Store store){
            var rows=store.Rows;
            var diag=rows.LastOrDefault(r=>HasStage(r,"session_diagnostic"));
            var counters=rows.LastOrDefault(r=>HasStage(r,"observer_stats"));
            var recent=rows.LastOrDefault(r=>Field(r,"qualification_state")!=null);
            var revoked=rows.FirstOrDefault(r=>Equals(Field(r,"read_revoked"),true)||
                HasStage(r,"stopped")||HasStage(r,"observer_unavailable")||Equals(Field(r,"qualification_state"),"revoked"));
            Revoked=revoked!=null;
            Grant=Revoked?"revoked":Word(recent,"qualification_state");
            Budget=Number(counters,"budget_used");Filtered=Number(counters,"target_filtered");
            HasTick=rows.Any(r=>HasStage(r,"tick")&&r["tick"]!=null&&ExpectedControllers(r));
            var lastTick=rows.LastOrDefault(r=>HasStage(r,"tick")&&r["tick"]!=null);
            Update=Word(diag,"install_state");Dispatch=Word(diag,"dispatch_install");
            Source=Word(diag,"session_source");
            Calls=Number(diag,"callback_count");Passes=Number(diag,"inspect_success");
            DispatchCalls=Number(diag,"dispatch_callbacks");DispatchPasses=Number(diag,"dispatch_success");
            bool update=Update=="enabled",dispatch=Dispatch=="enabled";
            bool originOk=Source=="CSession_Update"||Source=="missing"&&Dispatch=="missing";
            bool checkedUpdate=update&&Calls>0&&Passes>0&&Passes<=Calls&&originOk&&Word(diag,"inspect_reason")=="none";
            bool checkedDispatch=dispatch&&DispatchCalls>0&&DispatchPasses>0&&DispatchPasses<=DispatchCalls&&
                Source=="CSession_Dispatch"&&Word(diag,"dispatch_reason")=="none";
            InstallFailed=diag!=null&&!update&&!dispatch&&(Update!="not_attempted"||Dispatch!="not_attempted"&&Dispatch!="missing");
            Install=diag==null?"missing":update||dispatch?"observed":InstallFailed?"blocked":"pending";
            Callback=diag==null?"missing":update&&Calls>0||dispatch&&DispatchCalls>0?"observed":"zero";
            Checks=diag==null?"missing":checkedUpdate||checkedDispatch?"observed":Callback=="zero"?"pending":"rejected";
            bool stable=!Revoked&&Stable(rows);
            Anchor=lastTick!=null&&ReadyRow(lastTick)?lastTick:null;
            Activated=Anchor!=null&&Grant=="active"&&stable&&Checks=="observed"&&recent!=null&&ExpectedControllers(recent)&&
                Equals(Field(recent,"native_session_verified"),true)&&SameFrame(Anchor,recent);
            Reason=Revoked?Word(revoked,"revocation_reason"):InstallFailed?Word(diag,"profile_result")+"/"+Word(diag,"dispatch_profile"):
                Checks!="observed"?Word(diag,"inspect_reason")+"/"+Word(diag,"dispatch_reason"):Word(recent,"qualification_reason");
            // A bounded number of distinct native simulation samples is a
            // diagnostic stop hint, not a wall-clock lease or shared tick.
            // Wait through a complete diagnostic refresh. A fast game can
            // emit eight turns before the first 5 s counter snapshot.
            // No new diagnostic row is emitted if counters do not change.
            var ticks=rows.Where(r=>HasStage(r,"tick")&&ExpectedControllers(r)&&r["tick"]!=null).ToList();
            NoProgress=!Activated&&ticks.Select(r=>r["tick"]).Distinct().Take(8).Count()>=8&&
                UInt(ticks.Last()["monotonic_ms"])-UInt(ticks.First()["monotonic_ms"])>=6000;
        }
        public Map Summary(){
            return new Map{{"update",Update},{"dispatch",Dispatch},{"source",Source},{"update_calls",Calls},
                {"update_successes",Passes},{"dispatch_calls",DispatchCalls},{"dispatch_successes",DispatchPasses},
                {"qualification",Grant},{"reason",Reason},{"has_tick",HasTick},{"active_evidence",Activated},
                {"budget_used",Budget},{"filtered",Filtered}};
        }
    }
    static bool SameFrame(Map a,Map b){
        return a!=null&&b!=null&&Equals(a["pid"],b["pid"])&&Equals(a["session_id"],b["session_id"])&&
            new[]{"local_generation","session_epoch","membership_generation","member_a","member_b"}.All(k=>
                Field(a,k)!=null&&Equals(Field(a,k),Field(b,k)));
    }
    static bool SameWindow(Map a,Map b){
        return ReadyRow(a)&&ReadyRow(b)&&a["tick"]!=null&&Equals(a["tick"],b["tick"])&&
            a["game_date"]!=null&&Equals(a["game_date"],b["game_date"])&&
            Equals(Field(a,"member_a"),Field(b,"member_a"))&&Equals(Field(a,"member_b"),Field(b,"member_b"));
    }
    static bool MoveCategory(Map r){
        string category=Word(r,"category");
        return category=="fleet_fly_to_coordinates"||category=="fleet_send_to_location";
    }
    static bool CategoryPhases(List<Map> rows,bool host){
        return rows.Count==3&&Word(rows[0],"observed_stage")== (host?"broadcast":"receive")&&
            Word(rows[1],"observed_stage")=="execute_before"&&Word(rows[2],"observed_stage")=="execute_after"&&
            Field(rows[2],"reason")==null&&rows.All(r=>SameFrame(r,rows[0])&&ReadyRow(r));
    }
    static bool BuildPhase(Map row){
        return HasStage(row,"broadcast")||HasStage(row,"receive")||HasStage(row,"validate")||HasStage(row,"before")||HasStage(row,"after");
    }
    static bool BuildingReadback(List<Map> rows){
        Map before=rows[2],after=rows[3];
        long a,b;
        return Field(before,"reason")==null&&Field(after,"reason")==null&&
            Ref(before,"planet_id")&&Equals(Field(before,"planet_id"),Field(after,"planet_id"))&&
            Ref(after,"queue_item_id")&&Number(before,"order_count")>=0&&Number(before,"order_count")<UInt32.MaxValue&&
            Number(after,"order_count")==Number(before,"order_count")+1&&
            long.TryParse(Word(before,"amount_raw"),NumberStyles.AllowLeadingSign,CultureInfo.InvariantCulture,out a)&&
            long.TryParse(Word(after,"amount_raw"),NumberStyles.AllowLeadingSign,CultureInfo.InvariantCulture,out b);
    }
    // A transport serial identifies a diagnostic sample only. A pair of member
    // progress values is not a shared execution tick. Keep this evidence out
    // of HasRoster, SameWindow, command receipts and write eligibility.
    internal sealed class SerialSamples {
        public int Moves,Labs,UiMoves,UiLabs,Ships,ShipOrigins,Events,Rejected;
        public readonly List<Map> Items=new List<Map>();
        readonly Dictionary<string,int> reasons=new Dictionary<string,int>();
        static readonly string[] clockKeys={"member_a_tick","member_b_tick"};
        static bool EqualFields(Map a,Map b,IEnumerable<string> keys){
            return keys.All(k=>Equals(Field(a,k),Field(b,k)));
        }
        static bool Frame(Map row,Map anchor){
            return Equals(Field(row,"record_schema"),3)&&SameFrame(row,anchor)&&
                Equals(row["role"],anchor["role"])&&ExpectedControllers(row)&&FixedScene(row)&&
                Equals(Field(row,"native_role"),row["role"])&&
                Equals(Field(row,"native_local_key"),Field(anchor,"native_local_key"))&&
                Equals(Field(row,"native_session_verified"),true)&&Equals(Field(row,"roster_verified"),true)&&
                Equals(Field(row,"read_revoked"),false)&&Word(row,"qualification_state")=="active"&&
                clockKeys.All(k=>Ref(row,k))&&(row["tick"]==null||clockKeys.All(k=>Equals(Field(row,k),row["tick"])));
        }
        sealed class Interval {
            public long Lo,Hi;
            public bool Contains(Map r){
                return Lo>=0&&Hi>Lo&&clockKeys.All(k=>Lo<=Number(r,k)&&Number(r,k)<=Hi);
            }
        }
        // Use adjacent, explicitly aligned tick samples from each local file.
        // An incomplete tail waits for its next sample and never certifies an order.
        static Dictionary<Map,Interval> Bounds(List<Map> rows,Map anchor){
            var index=new Dictionary<Map,Interval>();
            Interval span=null;
            foreach(var row in rows){
                // A change of controller splits both sides of the current
                // interval. No serial straddling that break survives.
                if(!Frame(row,anchor)){span=null;continue;}
                if(HasStage(row,"tick")&&ReadyRow(row)){
                    long t=UInt(row["tick"]);
                    if(span!=null)span.Hi=t;
                    span=new Interval{Lo=t,Hi=-1};
                }else if(span!=null&&(HasStage(row,"command_category")||BuildPhase(row)))index[row]=span;
            }
            return index;
        }
        static string Serial(Map row){
            if(!BuildPhase(row)&&!HasStage(row,"command_category"))return null;
            if(!Ref(row,"source")||!Ref(row,"sequence")||Number(row,"sequence")==0)return null;
            return Field(row,"source")+"-"+Field(row,"sequence");
        }
        static bool Unnumbered(Map r,string origin,string member,int ai){
            return Word(r,"origin")==origin&&Equals(Field(r,"source_verified"),true)&&
                Equals(Field(r,"current_serial_known"),false)&&Equals(Field(r,"source"),Field(r,member))&&
                Field(r,"sequence")==null&&Number(r,"ai_flag")==ai&&r["operation_id"]==null&&r["command_id"]==null;
        }
        static bool Lab(Map r){
            return Number(r,"scope_country")==1&&Number(r,"colony_id")==1&&Number(r,"zone_id")==47&&
                Word(r,"build_type")=="building"&&Word(r,"build_key")=="building_research_lab_1"&&
                Number(r,"queue_id")==2&&Profiled(r);
        }
        static bool Ship(Map r){
            return Number(r,"scope_country")==2&&Word(r,"build_type")=="military_ship"&&
                Ref(r,"queue_id")&&Ref(r,"starbase_id")&&Ref(r,"design_id")&&
                new[]{"colony_id","species_id","district_key","build_key","zone_id","building_id","deposit_id"}.All(k=>Field(r,k)==null);
        }
        static bool Move(Map r){
            return MoveCategory(r)&&Number(r,"scope_country")==1&&Number(r,"fleet_id")==6&&Ref(r,"system_id");
        }
        static bool Amount(Map r,string key,out long value){
            return long.TryParse(Word(r,key),NumberStyles.AllowLeadingSign,CultureInfo.InvariantCulture,out value);
        }
        static bool QueueDelta(Map b,Map a){
            long alloys0,alloys1,minerals0,minerals1;
            if(!Ref(b,"order_count")||!Ref(a,"order_count")||!Ref(a,"queue_item_id")||
               Number(a,"order_count")!=Number(b,"order_count")+1||
               !Amount(b,"alloys_raw",out alloys0)||!Amount(a,"alloys_raw",out alloys1)||
               !Amount(b,"amount_raw",out minerals0)||!Amount(a,"amount_raw",out minerals1))return false;
            return Ship(a)?alloys0>alloys1:minerals0>minerals1;
        }
        void Reject(string reason){
            Rejected++;int n;reasons.TryGetValue(reason,out n);reasons[reason]=n+1;
        }
        static bool Phases(List<Map> rows,bool host,bool category){
            if(!category)return ShipStages(rows,host)&&rows.All(r=>BuildPhase(r)&&ShipSerial(r)!=null);
            return rows.Count==3&&rows.All(r=>CategorySerial(r)!=null)&&
                Word(rows[0],"observed_stage")== (host?"broadcast":"receive")&&
                Word(rows[1],"observed_stage")=="execute_before"&&Word(rows[2],"observed_stage")=="execute_after";
        }
        public SerialSamples(Store host,Store peer,SideCheck h,SideCheck p,bool matched){
            if(!matched||!FixedScene(h.Anchor)||!FixedScene(p.Anchor))return;
            foreach(var r in peer.Rows.Where(r=>Frame(r,p.Anchor)&&Unnumbered(r,"ui_post","member_b",0))){
                if(HasStage(r,"command_category")&&Word(r,"observed_stage")=="ui_post"&&Move(r))UiMoves++;
                if(HasStage(r,"ui_post")&&Lab(r))UiLabs++;
            }
            ShipOrigins=host.Rows.Count(r=>Frame(r,h.Anchor)&&HasStage(r,"ai_drain")&&Ship(r)&&Unnumbered(r,"ai_drain","member_a",1));
            var lh=Bounds(host.Rows,h.Anchor);var rp=Bounds(peer.Rows,p.Anchor);
            var left=host.Rows.ToLookup(Serial);var right=peer.Rows.ToLookup(Serial);
            foreach(string id in left.Select(g=>g.Key).Union(right.Select(g=>g.Key)).Where(k=>k!=null)){
                var l=left[id].ToList();var r=right[id].ToList();
                if(l.Count==0||r.Count==0){Reject("missing_side");continue;}
                var first=l[0];bool category=HasStage(first,"command_category");
                if(!Phases(l,true,category)||!Phases(r,false,category)){Reject("phase_missing_or_reused");continue;}
                var all=l.Concat(r);
                if(!l.All(x=>Frame(x,h.Anchor))||!r.All(x=>Frame(x,p.Anchor))||
                   !all.All(x=>x["operation_id"]==null&&x["command_id"]==null&&Field(x,"country_id")==null)){
                    Reject("scope_or_membership");continue;
                }
                int i=category?1:2;
                Map b=l[i],a=l[i+1],pb=r[i],pa=r[i+1];
                Interval one,two;
                if(!lh.TryGetValue(b,out one)||!rp.TryGetValue(pb,out two)||!lh.ContainsKey(a)||!rp.ContainsKey(pa)||
                   one!=lh[a]||two!=rp[pa]||one.Lo!=two.Lo||one.Hi!=two.Hi||!one.Contains(b)||!one.Contains(a)||
                   !EqualFields(b,pb,clockKeys)||!EqualFields(a,pa,clockKeys)||clockKeys.Any(k=>Number(b,k)>Number(a,k))||
                   b["game_date"]==null||a["game_date"]==null||!Equals(b["game_date"],pb["game_date"])||!Equals(a["game_date"],pa["game_date"])){
                    Reject("member_progress_unaligned");continue;
                }
                if(!all.All(x=>EqualFields(x,first,new[]{"ai_flag","scope_country"}))||
                   !all.All(x=>Field(x,"reason")==null||category&&(x==b||x==pb))){
                    Reject("identity_or_readback");continue;
                }
                string kind;
                if(category){
                    if(!all.All(x=>SameCategory(first,x))||!EqualFields(b,pb,new[]{"order_count","observed_system_id","native_order_id","history_option","reason"})||
                       !EqualFields(a,pa,new[]{"order_count","observed_system_id","native_order_id","history_option"})){
                        Reject("category_difference");continue;
                    }
                    if(Move(first)&&Number(first,"ai_flag")==0&&Equals(Field(first,"source"),Field(first,"member_b"))&&
                       Ref(b,"order_count")&&(Number(b,"order_count")==0?Word(b,"reason")=="no_current_order":
                         Field(b,"reason")==null&&Ref(b,"native_order_id")&&Ref(b,"observed_system_id"))&&
                       Ref(a,"order_count")&&Number(a,"order_count")>0&&Ref(a,"native_order_id")&&
                       Equals(Field(a,"observed_system_id"),Field(first,"system_id"))){
                        Moves++;kind="peer_move";
                    }else if(Word(first,"category")=="select_event_option"&&
                       (Equals(Field(first,"source"),Field(first,"member_a"))||Equals(Field(first,"source"),Field(first,"member_b")))&&
                       Number(first,"ai_flag")==0&&Ref(first,"event_instance_id")&&Ref(first,"event_definition")&&Ref(first,"option_index")&&
                       Word(b,"reason")=="history_absent"&&Field(b,"history_option")==null&&
                       Equals(Field(a,"history_option"),Field(first,"option_index"))){
                        Events++;kind="event_option";
                    }else{Reject("other_category_or_target");continue;}
                }else{
                    var values=new[]{"amount_raw","alloys_raw","order_count","queue_item_id","planet_id"};
                    if(!all.All(x=>Equals(Field(x,"diagnostic_only"),true)&&EqualFields(first,x,Payload.Concat(Detail)))||
                       !EqualFields(b,pb,values)||!EqualFields(a,pa,values)||!QueueDelta(b,a)){
                        Reject("queue_or_amount_incomplete_or_different");continue;
                    }
                    if(Lab(first)&&Number(first,"ai_flag")==0&&Equals(Field(first,"source"),Field(first,"member_b"))&&
                       Number(b,"planet_id")==22&&BuildingReadback(l)&&BuildingReadback(r)){
                        Labs++;kind="earth_lab";
                    }else if(Ship(first)&&Number(first,"ai_flag")==1&&Equals(Field(first,"source"),Field(first,"member_a"))){
                        Ships++;kind="ai_military_ship";
                    }else{Reject("other_build");continue;}
                }
                if(Items.Count>=32)continue;
                var example=new Map{{"kind",kind},{"source",Field(first,"source")},{"sequence",Field(first,"sequence")},
                    {"prior_aligned_sample",one.Lo},{"next_aligned_sample",one.Hi},{"execution_tick",null},
                    {"member_progress_before",clockKeys.Select(k=>Field(b,k)).ToArray()},
                    {"member_progress_after",clockKeys.Select(k=>Field(a,k)).ToArray()}};
                foreach(string k in new[]{"scope_country","fleet_id","system_id","native_order_id","observed_system_id","planet_id",
                    "starbase_id","design_id","zone_id","build_key","colony_id","queue_id","queue_item_id","event_instance_id","history_option"})
                    if(Field(a,k)!=null)example[k]=Field(a,k);
                foreach(string k in new[]{"order_count","amount_raw","alloys_raw"})
                    if(Field(b,k)!=null&&Field(a,k)!=null)example[k]=new[]{Field(b,k),Field(a,k)};
                Items.Add(example);
            }
        }
        public Map Summary(bool valid){
            return new Map{{"scope","diagnostic_only"},{"transport_usable",valid},{"common_execution_tick_verified",false},
                {"origin_to_serial_verified",false},{"authorization_verified",false},{"delivery_verified",false},
                {"fleet_moves",valid?Moves:0},{"labs",valid?Labs:0},{"ui_moves",valid?UiMoves:0},{"ui_labs",valid?UiLabs:0},
                {"ai_ship_orders",valid?Ships:0},{"ai_ship_origins",valid?ShipOrigins:0},{"events",valid?Events:0},
                {"reject_counts",reasons},{"examples",valid?Items:new List<Map>()},
                {"examples_truncated",valid&&Items.Count<Moves+Labs+Ships+Events}};
        }
    }
    internal sealed class FieldSamples {
        public readonly SerialSamples Serial;
        public int Moves,OtherMoves,UnattributedMoves,Events,PeerLabs,OtherBuilds,NaturalC,OriginsC,Unresolved,CategoryNoHeader,Disagreed;
        public int HostMoveHeaders,PeerMoveHeaders,HostBuildHeaders,PeerBuildHeaders;
        public int PeerUiMoves,PeerUiBuilds,PeerUiPosts,ArmyHeaders,DesignHeaders;
        public bool MatchedRoster,PeerHook,HostProbe;
        public readonly SideCheck Host,Guest;
        public readonly List<Map> Examples=new List<Map>();
        public FieldSamples(Store host,Store peer,bool fixedScene){
            Host=new SideCheck(host);Guest=new SideCheck(peer);
            MatchedRoster=Host.Activated&&Guest.Activated&&new[]{"member_a","member_b"}.All(
                k=>Equals(Field(Host.Anchor,k),Field(Guest.Anchor,k)));
            Serial=new SerialSamples(host,peer,Host,Guest,MatchedRoster&&fixedScene);
            var left=host.Rows;var right=peer.Rows;
            // The paired read API does not carry a simulation tick. Match
            // its own receipt to the active local frame, not to wall time.
            HostProbe=Host.Activated&&left.Any(r=>HasStage(r,"paired_probe")&&SameFrame(r,Host.Anchor)&&
                Native(r)&&ExpectedControllers(r)&&Equals(Field(r,"native_session_verified"),true)&&
                Equals(Field(r,"roster_verified"),true)&&Equals(Field(r,"native_role"),"Host")&&
                Equals(Field(r,"native_local_key"),Field(r,"member_a"))&&Equals(Field(r,"read_revoked"),false)&&
                Word(r,"qualification_state")=="active"&&Word(r,"method")=="get_status"&&Word(r,"status")=="ok"&&
                Equals(Field(r,"readback_confirmed"),true)&&Equals(Field(r,"country_id"),r["c"]));
            // Before transport allocates a sequence, retain genuine Peer
            // origins separately. Even a unique payload does not join them.
            PeerHook=right.Any(r=>HasStage(r,"observer_stats")&&Equals(Field(r,"peer_post_hook"),true));
            var ui=right.Where(r=>ReadyRow(r)&&Word(r,"origin")=="ui_post"&&Equals(Field(r,"source_verified"),true)&&
                Equals(Field(r,"current_serial_known"),false)&&Equals(Field(r,"source"),Field(r,"member_b"))&&
                Number(r,"ai_flag")==0&&r["command_id"]==null&&r["operation_id"]==null&&Field(r,"sequence")==null&&
                (HasStage(r,"ui_post")||HasStage(r,"command_category")&&Word(r,"observed_stage")=="ui_post")).ToList();
            PeerUiPosts=ui.Count;
            PeerUiMoves=ui.Count(r=>MoveCategory(r)&&Equals(Field(r,"scope_country"),r["b"])&&
                Ref(r,"fleet_id")&&Ref(r,"system_id")&&(!fixedScene||Number(r,"fleet_id")==6));
            PeerUiBuilds=ui.Count(r=>HasStage(r,"ui_post")&&Equals(Field(r,"scope_country"),r["b"])&&
                Word(r,"build_type")=="building"&&(!fixedScene||Word(r,"build_key")=="building_research_lab_1"&&
                    Number(r,"zone_id")==47&&Number(r,"colony_id")==1));
            OriginsC=left.Count(r=>HasStage(r,"ai_drain")&&Origin(r,"ai_drain",1)&&ReadyRow(r)&&
                !DiagnosticOnly(r)&&Equals(Field(r,"country_id"),r["c"]));
            // Distinct native source/sequence is mandatory, including for
            // two otherwise identical movements of a single fleet.
            var h=left.Where(r=>HasStage(r,"command_category")).ToLookup(CategorySerial);
            var p=right.Where(r=>HasStage(r,"command_category")).ToLookup(CategorySerial);
            CategoryNoHeader=h[null].Concat(p[null]).Count(r=>Word(r,"origin")!="ui_post"&&Word(r,"origin")!="ai_drain");
            HostMoveHeaders=left.Count(r=>MoveCategory(r)&&Word(r,"observed_stage")=="broadcast"&&CategorySerial(r)!=null);
            PeerMoveHeaders=right.Count(r=>MoveCategory(r)&&Word(r,"observed_stage")=="receive"&&CategorySerial(r)!=null);
            var hb=left.Where(BuildPhase).ToLookup(ShipSerial);var pb=right.Where(BuildPhase).ToLookup(ShipSerial);
            var movementCounts=new Dictionary<long,int>();
            foreach(var key in h.Select(g=>g.Key).Union(p.Select(g=>g.Key)).Where(k=>k!=null)){
                var l=h[key].ToList();var r=p[key].ToList();
                if(!hb[key].Any()&&!pb[key].Any()&&l.Count==1&&r.Count==1&&
                    Word(l[0],"observed_stage")=="broadcast"&&Word(r[0],"observed_stage")=="receive"&&
                    ReadyRow(l[0])&&ReadyRow(r[0])&&Word(l[0],"category")==Word(r[0],"category")){
                    // These extra probes have no execute callback. A design
                    // reference embedded in a draft is never a final new id.
                    if(Word(l[0],"category")=="move_army_to_orbit_command"&&SameCategory(l[0],r[0])){
                        ArmyHeaders++;continue;
                    }
                    if(Word(l[0],"category")=="create_or_update_ship_design"){
                        DesignHeaders++;continue;
                    }
                }
                if(hb[key].Any()||pb[key].Any()||!CategoryPhases(l,true)||!CategoryPhases(r,false)||
                    !l.Concat(r).All(row=>SameCategory(l[0],row))||!SameWindow(l[1],r[1])||!SameWindow(l[2],r[2])){
                    Unresolved++;continue;
                }
                if(MoveCategory(l[0])){
                    if(!l.Concat(r).All(row=>Number(row,"ai_flag")==0&&Ref(row,"fleet_id")&&Ref(row,"system_id")&&
                        Equals(Field(row,"source"),Field(row,"member_b"))&&Equals(Field(row,"scope_country"),row["b"]))){
                        UnattributedMoves++;continue;
                    }
                    if(new[]{l[2],r[2]}.Any(row=>Number(row,"order_count")<=0||!Ref(row,"native_order_id")||
                        !Ref(row,"observed_system_id")||!Equals(Field(row,"observed_system_id"),Field(row,"system_id")))){
                        Unresolved++;continue;
                    }
                    if(new[]{"native_order_id","observed_system_id","order_count"}.Any(k=>!Equals(Field(l[2],k),Field(r[2],k)))){
                        Disagreed++;continue;
                    }
                    long fleet=Number(l[0],"fleet_id");
                    if(fixedScene&&fleet!=6){OtherMoves++;continue;}
                    int count;movementCounts.TryGetValue(fleet,out count);movementCounts[fleet]=count+1;
                    Moves=Math.Max(Moves,count+1);Example(l[2],"peer_move");
                }else if(Word(l[0],"category")=="select_event_option"){
                    if(Field(l[2],"history_option")==null||Field(r[2],"history_option")==null){Unresolved++;continue;}
                    if(!Equals(Field(l[2],"history_option"),Field(l[0],"option_index"))||
                       !Equals(Field(l[2],"history_option"),Field(r[2],"history_option"))){Disagreed++;continue;}
                    Events++;Example(l[2],"event_option");
                }
            }
            HostBuildHeaders=left.Count(r=>HasStage(r,"broadcast")&&Equals(Field(r,"scope_country"),r["b"])&&ShipSerial(r)!=null);
            PeerBuildHeaders=right.Count(r=>HasStage(r,"receive")&&Equals(Field(r,"scope_country"),r["b"])&&ShipSerial(r)!=null);
            foreach(var key in hb.Select(g=>g.Key).Union(pb.Select(g=>g.Key)).Where(k=>k!=null)){
                var l=hb[key].ToList();var r=pb[key].ToList();
                if(h[key].Any()||p[key].Any()||!ShipStages(l,true)||!ShipStages(r,false)||
                    !l.Concat(r).All(row=>ReadyRow(row)&&Profiled(row)&&Field(row,"reason")==null&&Ref(row,"queue_id")&&
                        Ref(row,"colony_id")&&Detail.Concat(Payload).Concat(new[]{"scope_country"}).All(k=>Equals(Field(row,k),Field(l[0],k))))||
                    !SameWindow(l[2],r[2])||!SameWindow(l[3],r[3])||!BuildingReadback(l)||!BuildingReadback(r)){
                    Unresolved++;continue;
                }
                if(new[]{"planet_id","amount_raw","order_count","queue_item_id"}.Any(k=>
                    !Equals(Field(l[2],k),Field(r[2],k))||!Equals(Field(l[3],k),Field(r[3],k)))){
                    Disagreed++;continue;
                }
                if(l.Concat(r).All(row=>DiagnosticOnly(row)&&Equals(Field(row,"scope_country"),row["b"])&&
                    Field(row,"country_id")==null&&Equals(Field(row,"source"),Field(row,"member_b"))&&Number(row,"ai_flag")==0)){
                    if(Word(l[0],"build_type")=="building"&&(!fixedScene||Word(l[0],"build_key")=="building_research_lab_1"&&
                        Number(l[2],"planet_id")==22&&Number(l[0],"colony_id")==1&&Number(l[0],"zone_id")==47)){
                        PeerLabs++;Example(l[3],"peer_build");
                    }else OtherBuilds++;
                }else if(l.Concat(r).All(row=>SameCommand(l[0],row)&&Number(row,"ai_flag")==1&&
                    Equals(Field(row,"source"),Field(row,"member_a")))){
                    NaturalC++;Example(l[3],"c_build");
                }
            }
        }
        void Example(Map row,string type){
            if(Examples.Count>=12)return;
            var item=new Map{{"kind",type},{"tick",row["tick"]}};
            foreach(string key in new[]{"source","sequence","scope_country","country_id","fleet_id","system_id","native_order_id",
                "event_instance_id","option_index","planet_id","queue_id","queue_item_id","zone_id","build_key"})
                if(Field(row,key)!=null)item[key]=Field(row,key);
            Examples.Add(item);
        }
        public Map Counts(){
            return new Map{{"same_b_fleet_moves",Moves},{"other_fleet_moves",OtherMoves},{"unattributed_moves",UnattributedMoves},
                {"peer_builds",PeerLabs},{"other_peer_builds",OtherBuilds},{"c_natural_builds",NaturalC},{"c_ai_drain",OriginsC},
                {"army_headers",ArmyHeaders},{"design_headers",DesignHeaders},
                {"peer_ui_posts",PeerUiPosts},{"peer_ui_moves",PeerUiMoves},{"peer_ui_builds",PeerUiBuilds},
                {"peer_post_hook",PeerHook},{"host_paired_read",HostProbe},{"event_options",Events},{"unresolved",Unresolved},{"category_without_header",CategoryNoHeader},
                {"different_readbacks",Disagreed},{"host_move_headers",HostMoveHeaders},{"peer_move_headers",PeerMoveHeaders},
                {"host_b_build_headers",HostBuildHeaders},{"peer_b_build_headers",PeerBuildHeaders}};
        }
    }
    static void Issue(List<Map> issues,string code,string state,string what,string next){
        issues.Add(new Map{{"code",code},{"state",state},{"what",what},{"next",next}});
    }
    static void SessionIssues(List<Map> issues,string id,string label,SideCheck side){
        Issue(issues,id+".install",side.Install,label+" 会话入口 "+side.Update+" / "+side.Dispatch,
            side.Install=="observed"?"已记录安装分项":side.InstallFailed?"保留诊断，检查安装分项":"等候插件启动");
        Issue(issues,id+".callbacks",side.Callback,label+" 回调 "+side.Calls+" / "+side.DispatchCalls,
            side.Callback=="observed"?"已收到原生回调":"双方入局后推进至首次模拟回合");
        Issue(issues,id+".inspection",side.Checks,label+" 会话检查 "+side.Passes+" / "+side.DispatchPasses,
            side.Checks=="observed"?"来源 "+side.Source:"最近原因 "+side.Reason);
        Issue(issues,id+".qualification",side.Activated?"observed":side.Revoked?"revoked":"pending",
            label+" 资格 "+side.Grant,side.Revoked?"本轮不得继续使用旧资格":side.Activated?"只确认读取条件":"等候名册和会话匹配");
    }
    internal static Map Review(Map run,FieldSamples s,bool offline,bool complete,bool connected,bool contiguous,
        bool closed,bool draining,bool failed,int hostCount,int peerCount,int advertised,bool haveHealth){
        var issues=new List<Map>();
        bool fixedScene=FixedScene(run);
        bool ready=s.MatchedRoster&&s.Moves>=2&&s.PeerLabs>0&&s.Disagreed==0;
        // The two actions can be complete even if the automated probe or
        // pre-serial source is absent. Never ask people to replay an order
        // to compensate for missing instrumentation.
        bool diagnostics=ready&&s.HostProbe&&s.PeerUiMoves>=2&&s.PeerUiBuilds>0;
        var serial=s.Serial;
        bool valid=contiguous&&!failed&&(complete||connected&&!closed&&!draining&&haveHealth);
        bool seenMoves=valid&&serial.Moves>=2;
        bool seenLab=valid&&serial.Labs>0;
        bool reviewNow=seenMoves&&seenLab&&!ready;
        bool movesSubmitted=fixedScene&&valid&&(serial.UiMoves>=2||seenMoves);
        bool labSubmitted=fixedScene&&valid&&(serial.UiLabs>0||seenLab);
        bool revoked=s.Host.Revoked||s.Guest.Revoked;
        bool terminal=revoked||s.Host.InstallFailed||s.Guest.InstallFailed||s.Host.NoProgress||s.Guest.NoProgress;
        bool exhausted=s.Host.Budget>=2048||s.Guest.Budget>=2048;
        bool live=!offline&&!closed&&!draining&&!failed&&!complete;
        bool available=live&&connected&&contiguous&&haveHealth;
        string status,action;
        if(failed){
            status="failed";action="采集或传输异常，保留本轮。检查连接和两端采集窗口，勿重下命令。";
        }else if(offline){
            status="offline";action="离线重算已结束。仅核对原有记录，无需补做现场操作。";
        }else if(complete){
            status=diagnostics?"sealed_diagnostics":"sealed_with_gaps";
            action="双方封存且分段收齐。"+(reviewNow?"移动和实验室已记录，缺共同执行时间，无需重做。":diagnostics?"目标诊断样本齐全。":ready?"人工样本已齐，自动采集缺项已单列。":"缺项已单列。")+"等主机自动导出和朋友端确认后，在对话发“已封存”，暂不关闭游戏。";
        }else if(!connected||!contiguous){
            status="waiting";action="等候朋友端连接或补传。保持双方 4-Run 开启，暂不重复操作。";
        }else if(closed||draining){
            status="awaiting_seal";action="正在收尾。另一端若尚未封存，请在其窗口按 F 并确认。保持游戏运行。";
        }else if(!haveHealth){
            status="waiting";action=hostCount==0&&peerCount==0?
                "【已连接】现在可以启动群星了。双方保留这个窗口，核对主菜单校验码后，主机载入双人测试档。":
                "已连接。请保持窗口打开，等待两端的游戏开始记录。";
        }else if(terminal||!s.MatchedRoster){
            status="session_incomplete";
            action=terminal?"会话未能通过或资格已撤销，原因已记录。请暂停游戏，主机按 C 后在对话发“现场检查”，先不要按 F。无需重复动作。":
                "双方入局并正常推进，等待角色、双方名册和 AI 身份确认。";
        }else if(s.Disagreed>0||exhausted&&!ready){
            status="action_incomplete";action="已记录读回差异或诊断限额。请暂停游戏，主机按 C 后在对话发“现场检查”，先不要按 F。不再追加样本。";
        }else if(reviewNow){
            status="action_incomplete";action="两端已记到移动和实验室入队，缺共同执行时间。不要重做。请暂停游戏，主机按 C 后发“现场检查”，复核前不要按 F。";
        }else if(!ready){
            status="action_needed";
            action=movesSubmitted&&labSubmitted?"两个操作都已记录，等待核对。正常推进几天再暂停，按 C 后发“现场检查”，不要重复操作。":
                !movesSubmitted&&s.Moves<2?(fixedScene?"朋友选择太阳系初始军舰队。":"朋友选择自己的同一舰队。")+
                (s.Moves==0&&serial.UiMoves==0?"右键一次普通移动，待新命令出现后再右键另一处。":"再右键另一处普通移动。")+
                "已操作则等回传，勿连续重发。":
                labSubmitted?"已记录实验室操作，等待核对。无需重做。":
                (fixedScene?"朋友在地球的档案馆新建一次研究实验室。":"朋友在本国殖民地新建一座建筑。")+
                "已排队请勿重复。无空位请跳过，主机暂停后按 C，在对话发“现场检查”。";
        }else{
            status="ready_to_seal";action=(diagnostics?"目标诊断样本已到齐。":"人工样本已齐，自动项未全，勿重下命令。")+
                "请暂停游戏，主机按 C 后在对话发“现场检查”。复核前不要按 F。";
        }
        Issue(issues,"capture",failed?"failed":complete?"sealed":haveHealth?"live":"waiting","双端采集",
            complete?"两端均已排空并完整封存":"封存前只做动态检查");
        Issue(issues,"transfer",failed?"invalid":complete?"sealed":connected&&contiguous?"caught_up":"waiting",
            "朋友端已收 "+peerCount+" / "+(advertised<0?"未宣告":advertised.ToString()),
            complete?"分段已收齐":"保持连接，等待分段确认");
        SessionIssues(issues,"host","主机",s.Host);SessionIssues(issues,"peer","朋友",s.Guest);
        Issue(issues,"roster",s.MatchedRoster?"observed":revoked?"revoked":"pending","双方角色与名册",
            s.MatchedRoster?"原生键与控制者已核对":"需两位不同人类和目标 AI 的原生名册");
        Issue(issues,"host.paired_read",s.HostProbe?"observed":s.Host.Activated?"conditions_observed":"unconfirmed",
            "主机配对读取",s.HostProbe?"已见当前资格下 get_status 返回，未授予写权限":"尚无当前资格下的读取回执，保留自动探针诊断");
        Issue(issues,"peer.origin",s.PeerUiPosts>0?"observed":s.PeerHook?"optional":"unconfirmed",
            "朋友本地来源 "+s.PeerUiPosts+"，移动 "+s.PeerUiMoves+"，建筑 "+s.PeerUiBuilds,
            "单列分配序号前的原生来源，不推断后续命令身份");
        Issue(issues,"peer.moves",s.Moves>=2?"observed":s.OtherMoves>0?"alternative":"missing",
            "共同时间已核的同舰队移动 "+s.Moves+" / 2","需不同原生序号、目标和执行读回。其他舰队单列");
        Issue(issues,"peer.build",s.PeerLabs>0?"observed":s.OtherBuilds>0?"alternative":"missing",
            fixedScene?"共同时间已核的地球研究实验室 "+s.PeerLabs+" / 1":"朋友新建建筑 "+s.PeerLabs+" / 1",
            "只计朋友端样本，不计入 C。无合法位置可跳过");
        if(fixedScene&&valid){
            Issue(issues,"serial.moves",seenMoves?"observed":"pending","同一舰队双端序号和读回 "+serial.Moves,"不推断目的坐标或抵达");
            Issue(issues,"serial.lab",seenLab?"observed":"pending","地球研究实验室双端入队 "+serial.Labs,"不推断建筑竣工");
            Issue(issues,"serial.ai_ship",serial.Ships>0?"observed":"optional","电脑自行造舰双端入队 "+serial.Ships,"不认定外部代管权或交付");
        }
        Issue(issues,"readbacks",s.Disagreed>0?"difference":s.Unresolved>0?"incomplete":"no_difference_observed",
            "可见差异 "+s.Disagreed+"，未配齐 "+s.Unresolved,"保留各阶段，缺命令头不推断执行");
        Issue(issues,"c.origin",s.OriginsC>0?"observed":"optional","C 的 AI 来源 "+s.OriginsC,
            "分配序号前的观察单列，不把相似参数推为同一笔");
        Issue(issues,"c.build",s.NaturalC>0?"observed":"optional","C 的自然建设 "+s.NaturalC,"自然出现时采集，不替 C 下单");
        Issue(issues,"army.transport",s.ArmyHeaders>0?"header_only":"optional","陆军命令头 "+s.ArmyHeaders,
            "仅单支陆军传输观察，未验证执行");
        Issue(issues,"design.transport",s.DesignHeaders>0?"header_only":"optional","设计命令头 "+s.DesignHeaders,
            "仅传输观察，内嵌设计引用不能确认为最终设计");
        Issue(issues,"event.option",s.Events>0?"observed":"optional","事件选项读回 "+s.Events,"只记录自然触发的选项，不等事件");
        Issue(issues,"observer.budget",exhausted?"exhausted":"tracked","诊断预算与过滤","达到上限后不要求重做");
        foreach(string item in new[]{"external_authority","world_identity","ack_recipients","hold_release"})
            Issue(issues,"engine."+item,"development_required",item,"尚未实现，用户无需补采");
        return new Map{{"analysis_build",Build},{"run",run},{"status",status},{"action",action},
            {"serial_observations",serial.Summary(valid)},{"field_revision","field.1"},
            {"sealed_delivery",complete},{"can_continue",available&&!terminal&&!exhausted&&!reviewNow&&s.Disagreed==0},
            {"recommend_seal",available&&(ready||reviewNow||terminal||exhausted||s.Disagreed>0)},
            {"diagnostic_targets_observed",diagnostics&&!failed},{"requested_actions_observed",ready&&!failed},{"scope","diagnostics_only"},{"mp_supported",false},
            {"live_verified",false},{"origin_to_serial_verified",false},{"fixed_scene",fixedScene},
            {"host",s.Host.Summary()},{"peer",s.Guest.Summary()},{"counts",s.Counts()},{"issues",issues},
            {"examples",s.Examples},{"host_segments",hostCount},{"received",peerCount},{"remote_advertised",advertised}};
    }
    FieldSamples samples;
    int seenHost=-1,seenPeer=-1;
    string lastAdvice;
    bool suggestSeal,showDetails;
    string advice;
    void FieldReport(Map report,bool complete,bool contiguous,bool closed,bool failed,bool connected){
        if(samples==null||seenHost!=Source.Local.Count||seenPeer!=Peer.Count){
            samples=new FieldSamples(Source.Local,Peer,FixedScene(Run));
            seenHost=Source.Local.Count;seenPeer=Peer.Count;
        }
        var check=Review(Run,samples,offline,complete,connected,contiguous,closed,Draining,failed,
            Source.Local.Count,Peer.Count,Advertised,LocalHealth!=null&&RemoteHealth!=null);
        check["reported_utc"]=report["reported_utc"];
        report["field_status"]=check["status"];report["field_action"]=check["action"];
        report["field_recommend_seal"]=check["recommend_seal"];
        suggestSeal=(bool)check["recommend_seal"];advice=(string)check["action"];
        var msg="【现场检查】"+advice;
        var brief="主机会话 "+samples.Host.Checks+"，朋友会话 "+samples.Guest.Checks+
            "，主机实读 "+(samples.HostProbe?"已见":"待核")+"，名册 "+(samples.MatchedRoster?"已核":"待核")+"，朋友移动 "+samples.Moves+"/2，建筑 "+samples.PeerLabs+
            "/1，替代样本 "+(samples.OtherBuilds+samples.OtherMoves)+"，C 自然建设 "+samples.NaturalC+"，事件 "+samples.Events;
        var serial=(Map)check["serial_observations"];
        report["serial_observations"]=serial;
        report["field_revision"]=check["field_revision"];
        if((bool)serial["transport_usable"]&&FixedScene(Run)){
            brief="已在两端核对到移动 "+serial["fleet_moves"]+" 笔，地球研究实验室入队 "+serial["labs"]+
                " 笔，电脑自行造舰入队 "+serial["ai_ship_orders"]+" 笔。"+
                "严格时间检查通过的移动 "+samples.Moves+" 笔，实验室 "+samples.PeerLabs+" 笔。"+
                (samples.HostProbe?"主机已读取目标，未下单。":"主机读取待核。");
        }
        var text=new StringBuilder();
        text.AppendLine("本轮 "+Run["test_run_id"]+"  "+Build+"  "+check["reported_utc"]);
        text.AppendLine(msg);text.AppendLine(brief);
        text.AppendLine("仅检查诊断资料。自动传输、命令执行、世界一致性和业务授权分别判断。未观察的计数显示 -1。");
        foreach(var issue in (List<Map>)check["issues"])
            text.AppendLine("["+issue["state"]+"] "+issue["what"]+"　"+issue["next"]);
        SaveJson(P.Combine(Dir,"field-check.json"),check);
        Save(P.Combine(Dir,"field-check.txt"),U.GetBytes("\uFEFF"+text));
        if(!Console.IsOutputRedirected){
            if(showDetails)Console.WriteLine(text.ToString());
            else if(lastAdvice!=msg+brief){Console.WriteLine(msg);Console.WriteLine(brief);}
        }
        lastAdvice=msg+brief;showDetails=false;
    }
    long confirmUntil=-1;
    internal bool ConfirmSeal(long now,bool recommended){
        if(recommended)return true;
        if(now<=confirmUntil){
            if(confirmUntil-now>7650)return false; // ignore key autorepeat
            confirmUntil=-1;return true;
        }
        confirmUntil=now+8000;
        if(!Console.IsOutputRedirected)Console.WriteLine(
            Role=="Host"?"有缺项，按 C 查看。若已操作、条件不适用或决定结束，8 秒内再按一次 F 确认。":
            "请等主机确认收尾。8 秒内再按一次 F 确认封存。");
        return false;
    }
    string last,previousHint;
    internal static string PeerHint(bool complete,string fault,string link,bool closed,bool draining,int rows){
        if(complete)return "【回传完成】主机已确认收到本轮全部记录。无需打包，请等主机通知再退出。";
        if(fault!=null&&fault!=link)return "【回传未完成】请保留本窗口和游戏，告诉主机检查采集状态。";
        if(link!=null)return "正在等待主机连接。保持虚拟局域网连接，请勿重新配对。";
        if(closed||draining)return "正在收尾，等待主机确认。请保留本窗口和游戏。";
        if(rows==0)return "【已连接】等主机也显示已连接，再一起启动群星。请保留这个窗口。";
        return "正在自动回传。请等主机通知再操作，暂时不要按 F。";
    }
    Map comparison;
    int hosts=-1,peers=-1,advertised=-1;
    bool trailing;
    Map CurrentComparison(){
        bool incomplete=Source.Partial||RemotePartial;
        if(comparison==null||hosts!=Source.Local.Count||peers!=Peer.Count||advertised!=Advertised||incomplete!=trailing){
            comparison=Compare(Source.Local,Peer,Advertised,incomplete);
            hosts=Source.Local.Count;peers=Peer.Count;advertised=Advertised;trailing=incomplete;
        }
        return new Map(comparison);
    }
    static bool FailedHealth(Map h){
        return h!=null&&((bool)h["gap"]||(bool)h["timed_out"]||UInt(h["dropped"])>0||UInt(h["write_failed"])>0||
            h.ContainsKey("first_error")&&!Equals(h["first_error"],"")||
            ((bool)h["closed"]|| (bool)h["complete"])&&!SealClaim(h));
    }
    static string CaptureState(Map h,bool verified,bool draining,bool failed){
        if(failed||FailedHealth(h))return "incomplete";
        if(verified)return "complete";
        if(h==null)return "unknown";
        return draining||(bool)h["closed"]?"draining":"live";
    }
    static Map Latest(Store store){
        var result=new Map();
        foreach(string stage in new[]{"session_diagnostic","qualification","observer_stats"}){
            var row=store.Rows.LastOrDefault(r=>HasStage(r,stage)&&r["state"] is Map);
            if(row!=null)result[stage]=row["state"];
        }
        return result;
    }
    // Link liveness is advisory after the two terminal declarations have been
    // validated against their own numbered records. Capture and protocol errors
    // always take priority over a past success.
    internal Map Report(string fault,string link=null){
        bool host=Role=="Host";
        bool localClosed=Healthy(LocalHealth,Source.Local)&&!Source.Partial&&!DrainExpired&&!DrainIncomplete;
        bool remoteClosed=host?Healthy(RemoteHealth,Peer):hostCaptureVerified;
        bool transported=host?Advertised>0&&!Conflict&&Peer.Count==Advertised&&Peer.Highest==Peer.Count:
            acknowledged==Source.Local.Count&&acknowledged>0;
        bool contiguous=host&&transported&&!Source.Partial&&!RemotePartial&&!RemoteError&&Source.Local.Highest==Source.Local.Count;
        bool sealedTransfer=host?contiguous&&remoteClosed:sealedAck&&transported&&(!P0Run||remoteClosed);
        ObserveFailure(LocalHealth,false);ObserveFailure(RemoteHealth,true);
        bool bad=DrainIncomplete||FailedHealth(LocalHealth)||FailedHealth(RemoteHealth);
        bool pendingRemote=host&&Advertised>Peer.Count;
        if(bad)fault="capture_incomplete";
        if(DrainExpired){Remember("seal_timeout");if(!bad)fault="seal_timeout";}
        if(!bad&&!DrainExpired&&SealClaim(LocalHealth)&&!localClosed&&!Draining)fault="incomplete_local_tail";
        if(!bad&&host&&SealClaim(RemoteHealth)&&!pendingRemote&&(!remoteClosed||!contiguous))fault="sealed_transfer_incomplete";
        if(RemoteError){Remember("peer_capture_error");if(!bad&&fault==null)fault="peer_capture_error";}
        if(Conflict)fault="segment_conflict";
        if(fault!=null)Remember(fault);
        if(snapshots.Any(p=>p.Value.pending&&p.Key!="connection"&&p.Key!="report")&&fault==null)
            fault="snapshot_pending";
        bool captureComplete=localClosed&&sealedTransfer&&fault==null;
        bool releaseArchived=P0Run&&p0Released&&archivedReleases.Contains(activeVersion)&&
            !archiveConflicts.Contains(activeVersion)&&!bindingConflict;
        bool complete=captureComplete&&(!P0Run||releaseArchived);
        string connection=offline?"offline_replay":link??"connected";
        if(fault==null&&!complete&&link!=null)fault=offline?"unsealed_replay":link;
        Map result;
        if(host)result=CurrentComparison();
        else result=new Map{{"classification",acknowledged>0&&acknowledged==Source.Local.Count&&!Source.Partial?"transfer_acknowledged":"transfer_pending"},
            {"scope","diagnostic_segments_only"},{"acknowledged",acknowledged}};
        if(host){
            result["native_classification"]=result["classification"];
            result["native_reason"]=result["reason"];
        }
        if(fault!=null){result["classification"]="collection_or_transfer_failure";result["reason"]=fault;}
        result["connection"]=connection;
        result["analysis_build"]=Build;
        result["sealed_delivery"]=complete;
        result["diagnostic_delivery_complete"]=captureComplete;
        result["drain"]=DrainExpired?"timed_out":DrainIncomplete?"incomplete":localClosed?"complete":Draining?"pending":"open";
        result["local_capture_status"]=CaptureState(LocalHealth,localClosed,Draining,DrainExpired||DrainIncomplete);
        result["remote_capture_status"]=CaptureState(RemoteHealth,remoteClosed,pendingRemote,RemoteError);
        result["transport_complete"]=transported;
        result["control_released"]=P0Run&&p0Released;
        result["first_error"]=errors.FirstOrDefault();
        result["errors"]=errors.ToArray();
        if(P0Run){
            result["p0_local_frame"]=localFrame;result["p0_remote_frame"]=remoteFrame;
            result["release_confirmed"]=p0Released;
            result["delivery_scope"]="exchange_numbered_segments";
            result["same_process_forwarding_only"]=forwardingOnly;
            result["release_pair_archived"]=releaseArchived;
            result["sealed_control_observed"]=p0Seal&&RecentAdvances();
            result["delivery_stage"]=complete?"released_and_sealed":
                bindingConflict?"original_binding_mismatch":archiveConflicts.Contains(activeVersion)?"release_archive_conflict":
                !p0Released?"release_unconfirmed":!releaseArchived?"released_control_archive_missing":
                DrainExpired||DrainIncomplete||bad?"released_capture_incomplete":
                !localClosed?"released_local_seal_pending":
                !transported?"released_segment_transfer_pending":
                !remoteClosed?"released_peer_seal_missing":"released_delivery_pending";
            result["control_version"]=activeVersion;
            result["release_record_count"]=releases.Count;
            result["release_records"]=releases.Values.Reverse().Take(4).ToArray();
            result["release_archive_pattern"]="control-vVERSION-(local|remote).json";
            result["control_conflicts"]=conflicts.ToArray();
            if(priorReport.Count!=0)result["original_p0_report"]=priorReport;
            if(!offline)result["control_transport"]=new{
                channel="dedicated_tls",sessions=controlConnections,frames=heartbeatCount,duplicates=heartbeatDuplicates,
                recent_reciprocal_beats=RecentAdvances(),restored_high_water=restoredBeats,binding_conflict=bindingConflict,
                rejected_beats=rejectedBeats,local_beat=lastLocalBeat,remote_beat=lastRemoteBeat,
                local_echo_of_remote=localEchoBeat,remote_echo_of_local=remoteEchoBeat,
                local_advance_age_ms=lastLocalAdvance<0?null:(object)(elapsed.ElapsedMilliseconds-lastLocalAdvance),
                remote_advance_age_ms=lastRemoteAdvance<0?null:(object)(elapsed.ElapsedMilliseconds-lastRemoteAdvance),
                max_gap_ms=maxPulseGap,exchange_age_ms=lastPulse<0?null:(object)(elapsed.ElapsedMilliseconds-lastPulse),
                first_error=firstControlError,error=controlError,listener_error=acceptError,
                diagnostic_backlog=host?Math.Max(0,Advertised-Peer.Count):Math.Max(0,Source.Local.Count-acknowledged),
                snapshot_pending=pendingArchives.Count,immutable_conflicts=archiveConflicts.Count};
            result["heartbeat_io"]=heartbeatIO.Status();
            // I/O age is not readback or an authority lease. Only the DLL
            // can tell whether a duplicate or stale beat was rejected.
            result["control_file_age_ms"]=lastControlWrite<0?null:(object)(elapsed.ElapsedMilliseconds-lastControlWrite);
        }
        result["snapshot_io"]=snapshots.Where(p=>p.Value.count>0).ToDictionary(p=>p.Key,p=>p.Value.Status());
        result["offline"]=offline;
        result["run"]=Run;result["mp_supported"]=false;result["live_verified"]=false;
        result["reported_utc"]=DateTime.UtcNow.ToString("o");result["local_segments"]=Source.Local.Count;
        result["source"]="m56-"+Run["test_run_id"]+".jsonl";
        result["local_environment"]=Diff(Env);result["other_environment"]=Diff(RemoteEnv);
        result["export_layout"]="local and received / 8-digit segment number equals source line";
        result["valid_only_through_advertised_segments"]=true;
        if(LocalHealth!=null)result["local_capture"]=LocalHealth;
        if(RemoteHealth!=null)result["remote_capture"]=RemoteHealth;
        result[host?"host_diagnostics_latest":"peer_diagnostics_latest"]=Latest(Source.Local);
        if(host){
            result["peer_diagnostics_latest"]=Latest(Peer);
            var dim=Dimensions(Source.Local,Peer,contiguous,result);
            var proofRequired=!fixture||LocalHealth!=null||RemoteHealth!=null||Source.Local.Rows.Any(Native)||Peer.Rows.Any(Native);
            bool closed=localClosed&&remoteClosed;
            dim["capture_integrity"]=closed?"complete":proofRequired?"incomplete_or_live":"synthetic_fixture";
            dim["host_seal_declared"]=SealClaim(LocalHealth);dim["peer_seal_declared"]=SealClaim(RemoteHealth);
            dim["capture_declaration_integrity"]=SealClaim(LocalHealth)&&SealClaim(RemoteHealth)&&!DrainExpired?"complete":"incomplete_or_live";
            dim["sealed_transfer_integrity"]=sealedTransfer?"complete":"incomplete_or_live";
            dim["connection"]=connection;
            if(proofRequired){
                dim["result_consistency"]="unverified";
                if(!closed||fault!=null){
                    dim["common_order"]="invalid_window";
                    dim["observed_result_fields"]="insufficient";
                    dim["receiver_coverage"]="insufficient";
                }
                if(Equals(result["classification"],"consistent")){
                    result["classification"]="missing_evidence";result["reason"]="native_world_unverified";
                }
            }
            result["dimensions"]=dim;
            Snapshot("dimensions",Encode(dim));
            result["received"]=Peer.Count;result["gap_count"]=Gaps;result["duplicates"]=Duplicates;
            result["missing_from"]=Advertised>Peer.Count?(object)(Peer.Count+1):null;
            result["remote_advertised"]=Advertised;result["receipt"]="diagnostic_storage_only";
            if(RemoteEnv!=null&&Env!=null){
                result["same_configured_order"]=Equals(Env["mods"],RemoteEnv["mods"])&&!((string)Env["mods"]).Contains("unknown");
                result["same_installed_performance"]=Equals(Env["performance_manifest"],RemoteEnv["performance_manifest"])&&!Equals(Env["performance_manifest"],"unknown");
                result["matching_user_checksum"]=Equals(Env["menu_checksum"],RemoteEnv["menu_checksum"])&&!Equals(Env["menu_checksum"],"unknown");
            }
            if(!offline)Checkpoint(fault!=null&&fault!=link);
            if(!P0Run)FieldReport(result,complete,contiguous,localClosed||remoteClosed,
                fault!=null&&fault!=link&&fault!="sealed_transfer_incomplete"||
                fault=="sealed_transfer_incomplete"&&(offline||Advertised==Peer.Count),link==null);
        }
        Snapshot("connection",Encode(new{state=connection,reported_utc=result["reported_utc"],sealed_delivery=complete}));
        Snapshot("report",Encode(result));
        var msg=result["classification"]+"  "+fault+"  local="+Source.Local.Count+(host?"  peer="+Peer.Count:"  acknowledged="+acknowledged);
        if(LocalHealth!=null||Draining||DrainExpired)
            msg+="  capture="+(localClosed?"complete":DrainExpired||FailedHealth(LocalHealth)?"incomplete":Draining?"draining":"live");
        if(host&&RemoteHealth!=null)msg+="  remote_complete="+RemoteHealth["complete"];
        msg+="  connection="+connection+"  transport="+transported+"  sealed_delivery="+complete;
        if(P0Run)msg+="  control_released="+p0Released+"  frames="+localFrame+"/"+remoteFrame+
            "  stage="+result["delivery_stage"];
        if(last!=msg){
            if(Console.IsOutputRedirected||offline)Console.WriteLine(msg);
            else if(!P0Run&&fault!=null&&fault!=link)Console.WriteLine("请保留窗口，采集工具报告了异常："+fault);
            else if(!host&&complete)Console.WriteLine("朋友端已发送的记录都已收到确认。");
            if(P0Run&&!offline&&!Console.IsOutputRedirected){
                string hint=complete?"本轮已封存并回传，请查看 report.json 和 DSH 分项结果。":
                    fault!=null&&fault!=link?"采集或回传异常 "+(errors.FirstOrDefault()??fault)+"。停止新下单，核对交还。保留窗口，继续收集已有记录。":
                    link!=null?"请确认双方均运行 4-Run，并保持配对连接。":
                    Draining||p0Seal||localClosed||remoteClosed?"正在收齐双端记录。":
                    p0Released?"已核对两端交还，等待封存。":
                    LocalHealth==null||RemoteHealth==null||!localFrame||!remoteFrame?"已连接。进入隔离局，低速走时，等待双端采集和控制帧。":
                    "已收双端状态帧。请在 Host DSH 核验资格和本轮授权目标。";
                if(previousHint!=hint)Console.WriteLine(hint);
                previousHint=hint;
            }
            if(!P0Run&&!host&&!offline&&!Console.IsOutputRedirected){
                string tip=PeerHint(complete,fault,link,localClosed,Draining,Source.Local.Count);
                if(tip!=previousHint&&tip!=null)Console.WriteLine(tip);
                previousHint=tip;
            }
        }
        last=msg;
        return result;
    }
    static volatile bool stop;
    bool fixture;
    void SealStatus(string status){
        SaveJson(P.Combine(Dir,"seal.json"),new{status=status,limit_ms=DrainLimitMs,clock="Stopwatch",
            first_error=errors.FirstOrDefault(),reported_utc=DateTime.UtcNow.ToString("o")});
    }
    internal void RequestDrain(long now){
        if(Draining||DrainExpired||DrainIncomplete||LocalHealth!=null&&(bool)LocalHealth["closed"])return;
        var path=P.Combine(Plugin,"m56-"+Run["test_run_id"]+".finish");
        using(var f=new FileStream(path,FileMode.OpenOrCreate,FileAccess.Write)){}
        Draining=true;sealStart=now;SealStatus("requested");
        Console.WriteLine("正在保存本机最后一批记录，最多等 15 秒。请保持游戏和窗口打开。");
    }
    internal void CheckDrain(long now){
        ObserveFailure(LocalHealth,false);
        if(!DrainExpired&&!DrainIncomplete&&LocalHealth!=null&&(bool)LocalHealth["closed"]&&
            Source.Local.Count>=UInt(LocalHealth["projected"])&&(!Healthy(LocalHealth,Source.Local)||Source.Partial)){
            // No more bytes can arrive from this writer. All complete rows
            // stay available to Upload, including after a terminal failure.
            Remember("capture_incomplete");
            SealStatus("incomplete");DrainIncomplete=true;Draining=false;
            Console.WriteLine("写端已关闭，采集不完整。保留窗口回传已有分段，勿重发业务。");
        }
        if(Draining){
            if(Healthy(LocalHealth,Source.Local)&&!Source.Partial){SealStatus("complete");Draining=false;}
            else if(now-sealStart>=DrainLimitMs){
                Remember("seal_timeout");SealStatus("timed_out");DrainExpired=true;Draining=false;
                Console.WriteLine("保存超时，本轮记录不完整。请保留窗口，告诉主机检查进度。");
            }
        }
        Require(!DrainExpired,"seal_timeout");
    }
    internal void PollHealth(){
        var side=P.Combine(Plugin,"m56-"+Run["test_run_id"]+".progress.json");
        var fallback=P.ChangeExtension(side,"error.json");
        // Opening the current snapshot is authoritative. File.Exists can
        // transiently return false during a replace. Retry a missing name
        // only for a previously observed writer. Never substitute cached data.
        Map h=null;
        for(int retry=0;;retry++){
            try{h=CheckHealth(Parse(ReadShared(side)));break;}
            catch(FileNotFoundException){
                if(LocalHealth==null||retry==2)break;
                Thread.Sleep(10<<retry);
            }
        }
        if((h==null||!(bool)h["closed"])&&F.Exists(fallback)){
            var failed=CheckHealth(Parse(ReadShared(fallback)));
            Require(failed!=null&&(bool)failed["closed"]&&!(bool)failed["complete"]&&
                failed.ContainsKey("publish_pending")&&Equals(failed["publish_pending"],true)&&
                FailedHealth(failed)&&(h==null||Equals(failed["pid"],h["pid"])),"invalid_failure_declaration");
            h=failed;
        }
        if(h==null){
            if(LocalHealth!=null)throw new InvalidDataException("capture_progress_missing");
            if((!fixture||P0Run)&&Source.Local.Count!=0){
                if(awaitingProgress<0)awaitingProgress=elapsed.ElapsedMilliseconds;
                Require(elapsed.ElapsedMilliseconds-awaitingProgress<4000,"capture_progress_missing");
            }
            return;
        }
        Require(LocalHealth==null||!(bool)LocalHealth["closed"]||Equal(LocalHealth,h),"sealed_declaration_changed");
        if(P0Run)Source.Local.BindProducer(UInt(h["pid"]));
        LocalHealth=h;ObserveFailure(h,false);Snapshot("capture",Encode(h));
        if((bool)h["closed"]&&!Healthy(h,Source.Local)){
            // The writer may have published its last rows after our poll.
            Source.Poll();
            if(Source.Local.Count<UInt(h["projected"])&&!Draining&&!DrainExpired&&!DrainIncomplete){
                Draining=true;sealStart=elapsed.ElapsedMilliseconds;SealStatus("requested");
            }
        }
    }
    internal static FileStream OpenShared(string path){
        return new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete);
    }
    internal static byte[] ReadShared(string path,int limit=MaxConfig){
        using(var f=OpenShared(path)){
            Require(f.Length<=limit,"file_limit");
            return new BinaryReader(f).ReadBytes((int)f.Length);
        }
    }
    static string Reason(Exception e) {return e is SocketException ? "socket_"+((SocketException)e).SocketErrorCode : e is InvalidDataException ? e.Message : e.GetType().Name;}
    void RunLoop(bool isolated){
        fixture=isolated;
        bool host=Role=="Host";TcpListener listener=null;
        var timer=Stopwatch.StartNew();long received=-1,lastReport=-5000;
        if(host){
            listener=new TcpListener(IPAddress.Parse(Bind),(int)Ticket["port"]);
            listener.Start(4);
        }
        if(parent==null)Console.CancelKeyPress+=(s,e)=>{e.Cancel=true;stop=true;};
        Console.WriteLine((host?"主机":"朋友端")+"正在采集。记录保存在 "+Dir);
        Console.WriteLine("采集窗口已打开。请先等双方连接。断线后可用 4-Run.cmd 继续本轮，不用重新配对。");
        if(forwardingOnly)Console.WriteLine("原游戏已退出或进程不可核实。只续传本轮已记录的诊断分段，控制通道保持关闭。");
        else if(P0Run)Console.WriteLine("P0 通常会在双端交还后自动封存。确需手动收尾时，先核验已释放，再按 F。");
        else if(!Console.IsOutputRedirected)Console.WriteLine(host?"主机按 C 查看进度。请保持游戏和窗口打开，现场检查后再按 F 收尾。":"无需导出或复制。请听主机提示，再按 F 并确认封存。");
        string transferError=host?"waiting_for_peer":null;
        try{
            StartPumps(listener);
            while(!stop && !(isolated && F.Exists(P.Combine(Root,".finish")))){
                // A hidden process follows this exact process handle, not a
                // name scan or future game with the same PID. Process disappearance
                // is not evidence of a seal, release or complete transfer.
                if(parent!=null&&parent.HasExited&&parentDeadline==Int64.MaxValue)
                    parentDeadline=elapsed.ElapsedMilliseconds+ParentDrainMs;
                if(manualGame!=null&&manualGame.HasExited)forwardingOnly=true;
                if(elapsed.ElapsedMilliseconds>=parentDeadline)break;
                if(!Equal(Parse(Read(RunFile)),Run))break;
                string localFault=diagnosticsUnavailable?"diagnostic_store_unavailable":null;
                bool sealKey=false;
                try{
                    FlushControl();
                    if(parent==null&&!Console.IsInputRedirected&&Console.KeyAvailable){
                        var key=Console.ReadKey(true).Key;
                        sealKey=key==ConsoleKey.F;
                        if(key==ConsoleKey.C){showDetails=host;confirmUntil=-1;}
                    }
                    if(!diagnosticsUnavailable&&!forwardingOnly){
                        try{Source.Poll();}catch(Exception e){localFault=Reason(e);Remember(localFault);}
                        PollHealth();
                    }
                }catch(Exception e){localFault=Reason(e);}
                if(localFault!=null)Remember(localFault);
                try{if(!diagnosticsUnavailable&&!forwardingOnly)CheckDrain(elapsed.ElapsedMilliseconds);}
                catch(Exception e){Remember(Reason(e));if(localFault==null)localFault=Reason(e);}
                hostFault=localFault!=null;
                bool changed=false;
                try{
                    if(host){
                        var ready=P0Run?Interlocked.Exchange(ref pendingDiagnostic,null):null;
                        if(ready!=null){
                            using(ready)ServeDiagnostics(ready);
                            received=timer.ElapsedMilliseconds;changed=true;transferError=null;
                        }else if(!P0Run&&listener.Pending()){
                            using(var tcp=listener.AcceptTcpClient())Serve(tcp);
                            received=timer.ElapsedMilliseconds;changed=true;transferError=null;
                        }else if(received>=0 && timer.ElapsedMilliseconds-received>12000)transferError="peer_disconnected";
                    }else{Upload(localFault!=null);changed=true;transferError=null;}
                }catch(Exception e){
                    transferError=Reason(e);changed=true;
                    if(e is SocketException||e is IOException||e is AuthenticationException)Remember(transferError);
                    if(e is InvalidDataException||e is FormatException||e is DecoderFallbackException||e is InvalidCastException||e is KeyNotFoundException)
                        localFault=transferError;
                }
                if(!diagnosticsUnavailable){
                    long age=timer.ElapsedMilliseconds-lastReport;
                    try {
                        if((changed&&(!P0Run||age>=1000))||showDetails||sealKey||age>2000){
                            lastReport=timer.ElapsedMilliseconds;
                            Report(localFault,transferError);
                        }
                        if(!forwardingOnly&&parentDeadline==Int64.MaxValue&&!Draining&&!DrainExpired&&!DrainIncomplete&&!SealClaim(LocalHealth)){
                            if(p0Seal&&RecentAdvances())RequestDrain(elapsed.ElapsedMilliseconds);
                            else if(sealKey){
                                long now=elapsed.ElapsedMilliseconds;
                                if(ConfirmSeal(now,host&&suggestSeal))RequestDrain(now);
                            }
                        }
                    }catch(Exception e){
                        if(!P0Run||(!(e is IOException)&&!(e is UnauthorizedAccessException)&&!(e is InvalidDataException)))throw;
                        Remember(Reason(e));
                    }
                }
                // A queued backlog can immediately resume. Idle capture runs
                // at a lower rate than the independent control exchange.
                Thread.Sleep(P0Run?(host?100:!diagnosticsUnavailable&&transferError==null&&acknowledged<Source.Local.Count?50:450):(host?200:1500));
            }
        }finally{
            ShutdownPumps(listener);
            if(parentDeadline!=Int64.MaxValue&&!diagnosticsUnavailable){
                if(LocalHealth==null||!SealClaim(LocalHealth))Remember("writer_exit_not_sealed");
                try{Report(LocalHealth!=null&&SealClaim(LocalHealth)?null:"writer_exit_not_sealed","owner_exited");}
                catch(Exception e){Console.Error.WriteLine("final diagnostics: "+Reason(e));}
            }
        }
    }
    internal void OuterFailure(Exception e){
        string path=P.Combine(Dir,"report.json");
        // Report crashes and connection setup failures separately. A later
        // listener failure must not replace a sealed comparison. Damage while
        // parsing the numbered input or health metadata does invalidate it.
        bool invalid=e is InvalidDataException||e is DecoderFallbackException||e is FormatException||
            e is KeyNotFoundException||e is InvalidCastException||e is FileNotFoundException||e is OverflowException;
        Remember(Reason(e));
        var failure=new{classification="collection_or_transfer_failure",reason=Reason(e),run=Run,first_error=errors.FirstOrDefault(),
            errors=errors.ToArray(),sealed_delivery=false,
            reported_utc=DateTime.UtcNow.ToString("o"),invalid_evidence=invalid,mp_supported=false};
        SaveJson(P.Combine(Dir,"failure.json"),failure);
        bool keep=false;
        if(F.Exists(path)&&!invalid){
            var prior=Object(Json.DeserializeObject(U.GetString(Read(path))));
            keep=prior.ContainsKey("sealed_delivery")&&Equals(prior["sealed_delivery"],true)&&Equal(Object(prior["run"]),Run);
        }
        SaveJson(P.Combine(Dir,"connection.json"),new{state="exchange_stopped",error=Reason(e),sealed_delivery=keep});
        if(!keep){
            if(P0Run){
                // Report publication and control history have independent
                // lifetimes. Re-evaluate the original pair if startup failed
                // before Restore. Never copy a prior report's booleans.
                if(activeVersion==0&&releases.Count==0)RestoreControl(Dir);
                var summary=Object(Json.DeserializeObject(U.GetString(Encode(failure))));
                summary["control_version"]=activeVersion;
                summary["control_released"]=summary["release_confirmed"]=p0Released;
                summary["release_record_count"]=releases.Count;
                summary["release_records"]=releases.Values.Reverse().Take(4).ToArray();
                summary["control_conflicts"]=conflicts.ToArray();
                summary["release_archive_pattern"]="control-vVERSION-(local|remote).json";
                summary["connection"]="exchange_stopped";
                SaveJson(path,summary);
            }else SaveJson(path,failure);
            if(Role=="Host"){
                const string why="交换异常停止，当前资料不可判齐。保留目录并检查采集进程。";
                SaveJson(P.Combine(Dir,"field-check.json"),new{analysis_build=Build,run=Run,status="failed",action=why,
                    sealed_delivery=false,can_continue=false,recommend_seal=false,mp_supported=false,live_verified=false,
                    issues=new[]{new{code="exchange",state="failed",what="交换异常",next=why}},counts=new Map()});
                Save(P.Combine(Dir,"field-check.txt"),U.GetBytes("\uFEFF"+why));
            }
        }
    }
    public static int Main(string[] args){
        Exchange app=null;
        try{
            if(args.Length!=5&&!Console.IsOutputRedirected)Console.OutputEncoding=new UTF8Encoding(false);
            if(args.Length==3&&args[0]=="recompare"){
                var result=Recompare(args[1],args[2]);
                Console.WriteLine("Offline comparison "+result["classification"]+" ("+result["reason"]+"). Report: "+P.Combine(args[2],"report.json"));
                return Equals(result["classification"],"collection_or_transfer_failure")?2:0;
            }
            bool isolated=args.Length==3&&args[1]=="--isolated";
            bool unified=(args.Length==3||args.Length==5&&args[0]=="run"&&args[3]=="--parent")&&args[1]=="--unified";
            Require(args.Length==1||isolated||unified,"usage: Exchange pair | pair-field | run | ticket [--unified Host|Peer]");
            string role=unified?args[2]:F.ReadAllText(P.Combine(AppDomain.CurrentDomain.BaseDirectory,"..","role.txt")).Trim();
            string root=P.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments),"Paradox Interactive","Stellaris");
            if(isolated){
                root=P.GetFullPath(args[2]);
                Require(F.Exists(P.Combine(root,".isolated-exchange")),"isolated_fixture_required");
            }
            app=new Exchange(root,role){unified=unified};
            if(unified){
                // An existing launcher override moves only the plugin.
                // Keep private tickets, saves and evidence under the game documents root.
                var custom=Environment.GetEnvironmentVariable("STL_PLUGINS_DIR");
                if(!String.IsNullOrEmpty(custom)){
                    Require(System.Text.RegularExpressions.Regex.IsMatch(custom,@"\A[A-Za-z]:[\\/]"),
                            "absolute_plugins_directory_required");
                    string path=P.GetFullPath(custom).TrimEnd('\\');
                    Require(path.Length>3&&Directory.Exists(path),"invalid_plugins_directory");
                    for(var parentFolder=new DirectoryInfo(path);parentFolder!=null;parentFolder=parentFolder.Parent)
                        Require((parentFolder.Attributes&FileAttributes.ReparsePoint)==0,"linked_plugins_directory");
                    app.Plugin=P.Combine(path,"stellaris-ai-player");
                }
                var folder=new DirectoryInfo(AppDomain.CurrentDomain.BaseDirectory).Parent;
                Require(folder!=null&&String.Equals(folder.FullName,app.Plugin,StringComparison.OrdinalIgnoreCase)&&
                    (folder.Attributes&FileAttributes.ReparsePoint)==0,"run_from_installed_plugin");
                var meta=Parse(U.GetBytes(U.GetString(Read(P.Combine(app.Plugin,"unified.json"))).Trim()));
                Require(Equals(meta["build_id"],Build)&&UInt(meta["protocol_version"])==1&&
                    UInt(meta["dll_bytes"])==new FileInfo(P.Combine(app.Plugin,"stellaris_ai_player.dll")).Length,
                    "unified_build_mismatch");
                Require(args[0]=="pair"||args[0]=="ticket"||args[0]=="run","unified_action_required");
                if(args.Length==5){
                    int pid;
                    Require(Int32.TryParse(args[4],NumberStyles.None,CultureInfo.InvariantCulture,out pid)&&pid>0,"owner_pid_required");
                    app.parent=Process.GetProcessById(pid);
                    Require(app.parent.Handle!=IntPtr.Zero&&!app.parent.HasExited&&
                        String.Equals(app.parent.ProcessName,"stellaris",StringComparison.OrdinalIgnoreCase)&&
                        app.parent.SessionId==Process.GetCurrentProcess().SessionId,"invalid_game_owner");
                }
            }
            using(var mutex=new Mutex(false,@"Local\StellarisAI-M56-"+role+(isolated?"-lab":""))){
                // An automatic relaunch arrives while the previous game's
                // Exchange can still be draining AND closing its pumps after
                // its owner exited. Cover the whole bounded writer-exit path
                // (drain, both pump joins, and a short margin for poll/report
                // I/O). Waiting only the drain window let a fast round switch
                // fail before the old writer released the same-role mutex.
                // Manual launches still fail fast, and the ownership check
                // below still decides whether this round may be used.
                bool autoLaunch=args.Length==5&&args[0]=="run";
                try{Require(mutex.WaitOne(autoLaunch?ParentDrainMs+2*PumpShutdownMs+5000:0),"another_exchange_instance_running");}catch(AbandonedMutexException){}
                try {
                    if(args[0]=="pair")app.Pair(false,isolated);
                    else if(args[0]=="pair-field")app.Pair(true,isolated);
                    else if(args[0]=="ticket"){app.Open(true);app.PrintTicket();}
                    else if(args[0]=="run"){app.Open();app.RunLoop(isolated);}
                    else throw new InvalidDataException("unknown_action");
                }catch(Exception e){
                    if(app.Dir!=null&&args[0]=="run"){
                        try{app.OuterFailure(e);}catch(Exception){}
                    }
                    throw;
                }finally{
                    app.ReleaseOwner();
                    mutex.ReleaseMutex();
                }
            }
            return 0;
        }catch(Exception e){
            Console.Error.WriteLine("Exchange: "+Reason(e));return 1;
        }finally{
            if(app!=null&&app.Cert!=null)app.Cert.Dispose();
            if(app!=null&&app.parent!=null)app.parent.Dispose();
        }
    }
}
