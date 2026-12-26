// The x64 Windows .NET Framework installer contains the exact launcher ZIP.
// It runs as the caller, works offline, and never starts the game, launcher
// or MCP host. Destination and recovery paths are derived locally.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Web.Script.Serialization;
using Microsoft.Win32;
using Map = System.Collections.Generic.Dictionary<string,object>;

internal sealed class InstallPlugin {
    const string Id="stellaris-ai-player", Dll="stellaris_ai_player.dll", Manifest="stl-plugin.json";
    const string Transaction="Stellaris-AI-Player-Unified-1", Marker="transaction.txt";
    const string BackupPrefix=".sap-backup-";
    const string LauncherPage="https://github.com/Yidhar/stellaris-launcher/releases/tag/v0.1.15";
    static readonly UTF8Encoding Utf8=new UTF8Encoding(false,true);
    static readonly byte[] expectedBytes=new byte[32768],actualBytes=new byte[32768];
    static readonly JavaScriptSerializer Json=new JavaScriptSerializer{MaxJsonLength=65536,RecursionLimit=10};
    static readonly Regex Device=new Regex(@"^(?:CON|PRN|AUX|NUL|COM[0-9]|LPT[0-9])(?:\.|$)",
        RegexOptions.IgnoreCase|RegexOptions.CultureInvariant);
    readonly string plugins,target,pending,previous,next;

    static void Require(bool ok,string message){if(!ok)throw new InvalidOperationException(message);}
    static string PathOf(params string[] names){return Path.GetFullPath(Path.Combine(names));}
    static bool Same(string a,string b){return String.Equals(a,b,StringComparison.OrdinalIgnoreCase);}
    static void Plain(string path){
        Require((File.GetAttributes(path)&FileAttributes.ReparsePoint)==0,"发现链接或重定向路径，未继续安装 "+path);
    }
    static void CheckParents(string path){
        for(string d=path;d!=null;d=Path.GetDirectoryName(d)){
            Require(!File.Exists(d),"目录被文件占用 "+d);
            if(Directory.Exists(d))Plain(d);
        }
    }
    void EnsureClosed(){
        var games=Process.GetProcessesByName("stellaris");
        foreach(var game in games)game.Dispose();
        Require(games.Length==0,"请先正常退出 Stellaris。安装程序不会关闭其他程序。");
        // Never terminate DSH, another Node runtime or another plugin. Only
        // the exact helper executables under this installation block a swap.
        foreach(string relative in new[]{@"runtime\node.exe",@"exchange\Exchange.exe"}){
            string expected=PathOf(target,relative);
            if(!File.Exists(expected))continue;
            bool busy=false;
            foreach(var process in Process.GetProcessesByName(Path.GetFileNameWithoutExtension(expected))){
                using(process){
                    try{var module=process.MainModule;busy|=module!=null&&Same(module.FileName,expected);}
                    catch(InvalidOperationException){}
                    catch(System.ComponentModel.Win32Exception){}
                    catch(NotSupportedException){}
                    catch(System.Security.SecurityException){}
                }
            }
            Require(!busy,"请先退出正在使用本插件的辅助进程，再继续 "+expected);
        }
    }
    static bool FrameworkReady(){
        // Microsoft .NET Framework version table. Read only, including on a
        // machine without a Desktop profile or the community launcher.
        using(var machine=RegistryKey.OpenBaseKey(RegistryHive.LocalMachine,RegistryView.Registry32))
        using(var key=machine.OpenSubKey(@"SOFTWARE\Microsoft\NET Framework Setup\NDP\v4\Full",false))
            return key!=null&&Convert.ToInt32(key.GetValue("Release",0))>=461808;
    }
    static bool Binary64(string path,bool dll){
        if(!File.Exists(path))return false;
        Plain(path);
        using(var stream=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.Read|FileShare.Delete))
        using(var file=new BinaryReader(stream)){
            if(stream.Length<88||file.ReadUInt16()!=0x5A4D)return false;
            stream.Position=0x3C;
            int pe=file.ReadInt32();
            if(pe<64||pe>stream.Length-26)return false;
            stream.Position=pe;
            if(file.ReadUInt32()!=0x4550||file.ReadUInt16()!=0x8664)return false;
            stream.Position=pe+22L;
            return ((file.ReadUInt16()&0x2000)!=0)==dll&&file.ReadUInt16()==0x20B;
        }
    }
    static void DescribeLoader(string explicitPath){
        // A portable launcher can live anywhere. Do not start it even with
        // --version or plugins. Initial invocation and enumeration can modify
        // launcher state. Finding a binary says nothing about enablement.
        var candidates=new List<string>();
        if(explicitPath!=null){
            Require(Path.IsPathRooted(explicitPath),"--launcher 需要社区启动器的绝对文件或目录路径");
            string path=PathOf(explicitPath);
            if(File.Exists(path)){
                string name=Path.GetFileName(path);
                Require(Same(name,"stellaris-launcher.exe")||Same(name,"stl.exe"),"请选择社区启动器或 stl.exe");
                path=Path.GetDirectoryName(path);
            }
            candidates.Add(path);
        }else{
            // Some hosts redirect the Framework known-folder lookup for their
            // child processes. Probe the desktop user's ordinary locations too.
            foreach(string local in new[]{Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                                          Environment.GetEnvironmentVariable("LOCALAPPDATA"),
                                          Environment.GetEnvironmentVariable("USERPROFILE")}){
                if(String.IsNullOrEmpty(local)||!Regex.IsMatch(local,@"\A[A-Za-z]:[\\/]"))continue;
                try{
                    candidates.Add(PathOf(local,"Programs","Stellaris Launcher"));
                    if(Same(local,Environment.GetEnvironmentVariable("USERPROFILE")))
                        candidates.Add(PathOf(local,"AppData","Local","Programs","Stellaris Launcher"));
                }catch(ArgumentException){}catch(NotSupportedException){}catch(PathTooLongException){}
            }
            candidates.Add(Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location));
        }
        bool found=false;
        foreach(string folder in candidates.Distinct(StringComparer.OrdinalIgnoreCase)){
            try{
                bool gui=Binary64(PathOf(folder,"stellaris-launcher.exe"),false);
                bool cli=Binary64(PathOf(folder,"stl.exe"),false);
                if(!gui&&!cli)continue;
                found=true;
                Console.WriteLine("检测到社区启动器候选目录 "+folder+"  GUI="+gui+"  CLI="+cli);
            }catch(Exception){
                Console.WriteLine("无法只读核对启动器候选目录 "+folder);
            }
        }
        if(!found)Console.WriteLine("未在候选目录发现社区启动器。便携版可用 --check --launcher 目录 只读核对。");
        Console.WriteLine("加载 DLL 需要兼容的社区启动器，参考 stl 0.1.15 "+LauncherPage);
        Console.WriteLine("请核对游戏版本，在所选播放集中启用插件并由该启动器启动游戏。版本和启用状态尚未验证。");
        Console.WriteLine("Peer 使用相同安装包，无需 DSH 或额外安装 Node.js。");
    }
    InstallPlugin(){
        Require(Environment.Is64BitOperatingSystem,"需要 Windows x64");
        string custom=Environment.GetEnvironmentVariable("STL_PLUGINS_DIR");
        if(String.IsNullOrEmpty(custom)){
            string docs=Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments);
            Require(Path.IsPathRooted(docs)&&Directory.Exists(docs),"Windows 文档目录不可用");
            plugins=PathOf(docs,"Paradox Interactive","Stellaris","plugins");
        }else{
            // Match the launcher's existing override. Never create an
            // arbitrary parent, follow a junction, or set the variable.
            Require(Regex.IsMatch(custom,@"\A[A-Za-z]:[\\/]"),"STL_PLUGINS_DIR 需要已存在的本地绝对目录");
            string path=PathOf(custom).TrimEnd('\\');
            Require(path.Length>3&&Directory.Exists(path),"请先核对现有 STL_PLUGINS_DIR 目录");
            CheckParents(path);
            plugins=path;
        }
        target=PathOf(plugins,Id);
        pending=PathOf(plugins,".sap-pending");
        previous=PathOf(pending,"previous");
        next=PathOf(pending,"next");
        CheckParents(target);CheckParents(pending);
    }
    static Stream Resource(string name){
        var stream=Assembly.GetExecutingAssembly().GetManifestResourceStream(name);
        Require(stream!=null,"内置文件缺失 "+name);
        return stream;
    }
    static void CheckName(string name){
        Require(name.Length>0&&name.Length<4096&&!Path.IsPathRooted(name)&&name.IndexOf('\\')<0,
                "无效载荷路径");
        foreach(var part in name.Split('/')){
            Require(part.Length>0&&part.Trim()==part&&!part.EndsWith(".")&&
                part.IndexOfAny(Path.GetInvalidFileNameChars())<0&&!Device.IsMatch(part),"无效文件名 "+part);
        }
        var first=name.Split('/')[0];
        Require(!Same(first,"logs")&&!Same(first,"config")&&!Same(first,"m56-run.json"),
            "安装包不可携带运行配置或日志");
    }
    static Dictionary<string,long> Inventory(){
        var rows=new Dictionary<string,long>(StringComparer.OrdinalIgnoreCase);
        long total=0;
        using(var input=new StreamReader(Resource("Plugin.tsv"),Utf8)){
            string row;
            while((row=input.ReadLine())!=null){
                var cells=row.Split('\t');
                long size;
                Require(cells.Length==2,"安装清单格式错误");
                Require(Int64.TryParse(cells[0],out size)&&size>=0&&size<=256L*1024*1024,"安装文件长度异常");
                CheckName(cells[1]);
                total+=size;rows.Add(cells[1],size);
                Require(rows.Count<=40000&&total<=1024L*1024*1024,"安装清单超出上限");
            }
        }
        foreach(var file in new[]{Manifest,Dll,"unified.json","runtime/node.exe","runtime/LICENSE",
            "exchange/Exchange.exe","defaults/stellaris_ai_player.ini","mcp-server/dist/index.js",
            "mcp-server/P0.mjs","mcp-server/protocol.json","mcp-server/package.json","mcp-server/package-lock.json",
            "mcp-server/node_modules/@modelcontextprotocol/sdk/package.json","mcp-server/node_modules/zod/package.json",
            "Host-DSH.cmd","Host-Status.cmd","Host-Control.cmd","Host-Control.mjs","mcp-server/dist/host-control.js","Remove-DSH.cmd","3-Pair.cmd","3a-Ticket.cmd","4-Run.cmd",
            "mcp-server/dist/desktop-link.js","Host-DSH.mjs","Host-Session.mjs","Host-Presets.mjs",
            "Host-Design.mjs","Host-Journal.mjs","LICENSE","THIRD-PARTY-LICENSES/NOTICE.md"})
            Require(rows.ContainsKey(file)&&rows[file]>0,"安装清单缺少 "+file);
        return rows;
    }
    static bool SameBytes(Stream expected,Stream actual){
        var a=expectedBytes;var b=actualBytes;
        for(;;){
            int n=expected.Read(a,0,a.Length);
            if(n==0)return actual.ReadByte()==-1;
            int used=0;
            while(used<n){
                int read=actual.Read(b,used,n-used);
                if(read==0)return false;
                used+=read;
            }
            for(int i=0;i<n;++i)if(a[i]!=b[i])return false;
        }
    }
    void Extract(){
        var files=Inventory();
        Directory.CreateDirectory(next);Plain(next);
        using(var zip=new ZipArchive(Resource("Plugin.zip"),ZipArchiveMode.Read)){
            Require(zip.Entries.Count==files.Count,"安装包数量不匹配");
            foreach(var entry in zip.Entries){
                Require(entry.FullName.StartsWith(Id+"/",StringComparison.Ordinal),"安装包根目录不符");
                string name=entry.FullName.Substring(Id.Length+1);
                CheckName(name);
                long size;
                Require(files.TryGetValue(name,out size)&&entry.Length==size,"清单不匹配 "+name);
                files.Remove(name);
                string file=PathOf(next,name.Replace('/','\\')),folder=Path.GetDirectoryName(file);
                Require(file.StartsWith(next+"\\",StringComparison.OrdinalIgnoreCase),"文件超出插件暂存目录");
                CheckParents(folder);Directory.CreateDirectory(folder);
                using(var input=entry.Open())
                using(var output=new FileStream(file,FileMode.CreateNew,FileAccess.Write,FileShare.None)){
                    input.CopyTo(output);
                    Require(output.Length==size,"解压长度异常 "+name);
                }
                using(var input=entry.Open())
                using(var output=File.OpenRead(file))Require(SameBytes(input,output),"解压内容不匹配 "+name);
            }
        }
        Require(files.Count==0,"安装包缺少部分文件");
    }
    static Map Read(string path){
        Plain(path);
        Require(new FileInfo(path).Length<=65536,"插件元数据异常");
        return Json.Deserialize<Map>(File.ReadAllText(path,Utf8));
    }
    static string Verify(string dir){
        CheckParents(dir);
        var info=Read(PathOf(dir,Manifest));
        var meta=Read(PathOf(dir,"unified.json"));
        var dll=PathOf(dir,Dll);Plain(dll);
        string build=(string)meta["build_id"];
        Require(Equals(info["id"],Id)&&Equals(info["dll"],Dll)&&Equals(meta["protocol_version"],1)&&
            Regex.IsMatch(build,@"\AM5\.6-p0-[0-9]{8}\.[0-9]+\z")&&
            Convert.ToInt64(meta["dll_bytes"])==new FileInfo(dll).Length,
            "目录并非兼容的统一插件，未覆盖。请按原插件的恢复说明处理。");
        return build;
    }
    static void VerifyRuntime(string dir){
        foreach(string file in new[]{Dll,@"runtime\node.exe",@"exchange\Exchange.exe"}){
            string full=PathOf(dir,file);
            CheckParents(Path.GetDirectoryName(full));
            Require(Binary64(full,file==Dll),"缺少有效的 x64 插件或运行程序 "+file);
        }
    }
    void Inspect(){
        if(Directory.Exists(pending))Console.WriteLine("存在中断记录。可在游戏关闭后使用 --recover 恢复。");
        if(!Directory.Exists(target)){
            Console.WriteLine("尚未在此安装统一插件。");
            return;
        }
        string build=Verify(target);
        Console.WriteLine("现有版本 "+build);
        VerifyRuntime(target);
        string ini=PathOf(target,"config","stellaris_ai_player.ini");
        Console.WriteLine(File.Exists(ini)?"检测到插件配置，未读取配置值。":"插件配置缺失，加载时可能采用默认值。");
        var inventory=Inventory();
        using(var zip=new ZipArchive(Resource("Plugin.zip"),ZipArchiveMode.Read)){
            var meta=zip.GetEntry(Id+"/unified.json");
            Require(meta!=null&&meta.Length<=65536,"内置版本信息缺失");
            using(var input=new StreamReader(meta.Open(),Utf8)){
                var info=Json.Deserialize<Map>(input.ReadToEnd());
                if(!Equals(info["build_id"],build)){
                    Console.WriteLine("本安装包版本不同。请用对应版本的安装包逐文件比较。");
                    return;
                }
            }
            foreach(var entry in zip.Entries){
                Require(entry.FullName.StartsWith(Id+"/",StringComparison.Ordinal),"安装包根目录不符");
                string name=entry.FullName.Substring(Id.Length+1);
                long size;
                Require(inventory.TryGetValue(name,out size)&&entry.Length==size,"安装清单不匹配 "+name);
                inventory.Remove(name);
                string path=PathOf(target,name.Replace('/','\\'));
                CheckParents(Path.GetDirectoryName(path));Plain(path);
                using(var wanted=entry.Open())
                using(var actual=File.OpenRead(path))Require(SameBytes(wanted,actual),"已安装文件与包内文件不同 "+name);
            }
        }
        Require(inventory.Count==0,"内置文件缺失");
        Console.WriteLine("已安装的发行文件与此安装包逐字节一致。未验证插件实际加载、DSH 连接或游戏运行。");
    }
    void Backups(){
        if(!Directory.Exists(plugins))return;
        int count=0;
        foreach(string path in Directory.GetDirectories(plugins,BackupPrefix+"*")){
            string id=Path.GetFileName(path).Substring(BackupPrefix.Length);
            if(!Regex.IsMatch(id,@"\A[0-9a-f]{32}\z"))continue;
            try{
                CheckTransaction(path);
                string previousVersion=PathOf(path,"previous");
                if(!Directory.Exists(previousVersion))continue;
                Console.WriteLine("备份 "+Verify(previousVersion)+"  --restore "+id);
                ++count;
            }catch(Exception){Console.WriteLine("保留无法核实的备份 "+id);}
        }
        if(count==0)Console.WriteLine("未找到可识别的插件备份。");
    }
    static void CopyFile(string from,string to){
        Plain(from);File.Copy(from,to,false);
        using(var a=File.OpenRead(from))
        using(var b=File.OpenRead(to))Require(SameBytes(a,b),"本地文件复制不完整 "+from);
    }
    static void CopyTree(string from,string to,string liveRoot=null){
        Plain(from);CheckParents(to);
        Require(!Directory.Exists(to),"同名目标目录已存在 "+to);
        Directory.CreateDirectory(to);
        foreach(var file in Directory.GetFiles(from)){
            string name=Path.GetFileName(file);
            // Restoring a binary/config snapshot is not authorization to
            // restart its paired exchange or assume the previous role.
            if(liveRoot!=null&&(Same(name,"m56-run.json")||Same(name,"m51-observe.enabled")))continue;
            CopyFile(file,PathOf(to,name));
        }
        foreach(var dir in Directory.GetDirectories(from)){
            string name=Path.GetFileName(dir);
            if(liveRoot!=null&&(Same(name,"config")||Same(name,"logs"))&&Directory.Exists(PathOf(liveRoot,name)))continue;
            CopyTree(dir,PathOf(to,name));
        }
    }
    void PreserveLocal(bool existing){
        if(existing){
            foreach(var folder in new[]{"config","logs"}){
                string from=PathOf(target,folder);
                Require(!File.Exists(from),"本地配置或记录目录被文件占用 "+folder);
                if(Directory.Exists(from))CopyTree(from,PathOf(next,folder));
            }
            // Earlier servers stored the cursor outside logs. Keep it only
            // when there is no newer checkpoint. Never re-enable a pairing.
            string old=PathOf(target,"local-m56","consumer.json");
            string checkpoint=PathOf(next,"logs","local-m56","consumer.json");
            if(File.Exists(old)&&!File.Exists(checkpoint)){
                CheckParents(Path.GetDirectoryName(old));CheckParents(Path.GetDirectoryName(checkpoint));
                Directory.CreateDirectory(Path.GetDirectoryName(checkpoint));
                CopyFile(old,checkpoint);
            }
        }
        string config=PathOf(next,"config");
        CheckParents(config);Directory.CreateDirectory(config);
        string ini=PathOf(config,"stellaris_ai_player.ini");
        string defaults=PathOf(next,"defaults","stellaris_ai_player.ini");
        if(!File.Exists(ini)&&File.Exists(defaults))CopyFile(defaults,ini);
    }
    void Move(string from,string to){
        CheckParents(from);CheckParents(to);
        Require(from.StartsWith(plugins+"\\",StringComparison.OrdinalIgnoreCase)&&
                to.StartsWith(plugins+"\\",StringComparison.OrdinalIgnoreCase),"安装目录不一致");
        EnsureClosed();Directory.Move(from,to);
    }
    static void CheckTransaction(string path){
        CheckParents(path);
        string marker=PathOf(path,Marker);Plain(marker);
        Require(new FileInfo(marker).Length<128&&File.ReadAllText(marker,Utf8)==Transaction,
            "存在无法核实的恢复记录，请保留该目录 "+path);
    }
    void Begin(){
        string temp=PathOf(plugins,".sap-init-"+Guid.NewGuid().ToString("N"));
        Require(!Directory.Exists(temp),"安装暂存目录冲突");
        Directory.CreateDirectory(temp);Plain(temp);
        using(var file=new FileStream(PathOf(temp,Marker),FileMode.CreateNew,FileAccess.Write,FileShare.None)){
            var data=Utf8.GetBytes(Transaction);file.Write(data,0,data.Length);file.Flush(true);
        }
        Move(temp,pending);
    }
    static void LauncherImportHelp(bool restore){
        string setup=Assembly.GetExecutingAssembly().Location;
        string zip=Regex.Replace(setup,@"-Setup\.exe\z","-Launcher.zip",RegexOptions.IgnoreCase);
        string package=!Same(zip,setup)&&File.Exists(zip)?Path.GetFileName(zip):"同版发行包中的 *-Launcher.zip";
        Console.Error.WriteLine("安装暂存目录无法写入，本次尚未替换插件。无需更改系统权限或关闭保护。");
        Console.Error.WriteLine("请保留旧包、配置和日志，不要先卸载插件。");
        Console.Error.WriteLine(restore?"要回退，请使用目标旧版本的 *-Launcher.zip。":
            "也可用社区启动器导入 "+package+"。回退时按同样步骤导入旧版 *-Launcher.zip。");
        Console.Error.WriteLine("将压缩包解压到新空目录，在社区启动器的「插件 → 安装插件」中选择直接包含 stl-plugin.json 的 stellaris-ai-player 文件夹。");
        Console.Error.WriteLine("导入后请核对版本。如果启动器也拒绝写入，请保留原安装。");
    }
    void Finish(){
        CheckTransaction(pending);
        if(Directory.Exists(previous)||Directory.Exists(next)){
            string id=Guid.NewGuid().ToString("N");
            bool canRestore=Directory.Exists(previous);
            Move(pending,PathOf(plugins,BackupPrefix+id));
            if(canRestore)Console.WriteLine("已完整保留上个插件版本。用本程序加参数 --restore "+id+" 可恢复。");
            else Console.WriteLine("已保留未完成的暂存目录 "+BackupPrefix+id);
        }else{
            // A crash between unlinking the marker and removing the folder
            // must never leave an unverifiable active transaction.
            string completed=PathOf(plugins,".sap-complete-"+Guid.NewGuid().ToString("N"));
            Move(pending,completed);
            File.Delete(PathOf(completed,Marker));
            Directory.Delete(completed,false);
        }
    }
    void Recover(){
        if(!Directory.Exists(pending))return;
        CheckTransaction(pending);
        if(!Directory.Exists(target)&&Directory.Exists(previous)){
            Verify(previous);
            Move(previous,target);
            Console.WriteLine("上次安装中断，已将旧插件放回原位。");
        }else if(Directory.Exists(target)&&Directory.Exists(previous)){
            Require(!Directory.Exists(next),"发现并存的安装目标及两个事务副本，请保留目录人工核对");
            Verify(target);
            VerifyRuntime(target);
        }
        Finish();
    }
    void Install(string[] args){
        var switches=args.ToList();
        string launcher=null;
        int flag=switches.IndexOf("--launcher");
        if(flag>=0){
            Require(flag+1<switches.Count,"--launcher 后需要指定启动器目录");
            launcher=switches[flag+1];switches.RemoveRange(flag,2);
            args=switches.ToArray();
        }
        Console.WriteLine("插件位置 "+target);
        if(args.Length==1&&args[0]=="--list-backups"){Backups();return;}
        if(args.Length==1&&args[0]=="--check"){
            DescribeLoader(launcher);
            Require(FrameworkReady(),"需要 .NET Framework 4.7.2 或更高版本");
            Inspect();return;
        }
        bool restore=args.Length==2&&args[0]=="--restore"&&Regex.IsMatch(args[1],@"\A[0-9a-f]{32}\z");
        bool upgrade=args.Length==1&&args[0]=="--upgrade";
        bool recover=args.Length==1&&args[0]=="--recover";
        Require(args.Length==0||upgrade||restore||recover,
            "支持 --check、--list-backups、--upgrade、--recover 或 --restore 备份编号，可附 --launcher 目录");
        EnsureClosed();
        Recover();
        if(recover)return;
        Require(FrameworkReady(),"需要 .NET Framework 4.7.2 或更高版本");
        DescribeLoader(launcher);
        bool existing=Directory.Exists(target);
        string installed=null;
        if(existing){
            installed=Verify(target);
            Console.WriteLine("现有版本 "+installed);
            if(!upgrade&&!restore){
                Require(!Console.IsInputRedirected,"目标已存在，升级请明确指定 --upgrade");
                Console.WriteLine("升级会保留原插件、配置与日志。请先关闭本插件的辅助程序，输入 U 继续。");
                if(!Same(Console.ReadLine(),"U"))return;
            }
            using(File.Open(PathOf(target,Dll),FileMode.Open,FileAccess.Read,FileShare.None)){}
        }
        string backup=null;
        if(restore){
            string source=PathOf(plugins,BackupPrefix+args[1]);CheckTransaction(source);
            backup=PathOf(source,"previous");Verify(backup);
        }
        // Only offer a separate launcher import before the transaction
        // starts. After a swap begins the recovery record takes precedence.
        try{
            Directory.CreateDirectory(plugins);CheckParents(plugins);
            Begin();
        }catch(UnauthorizedAccessException){
            if(!Directory.Exists(pending))LauncherImportHelp(restore);
            throw;
        }
        try{
            if(restore)CopyTree(backup,next,target);else Extract();
            string build=Verify(next);
            VerifyRuntime(next);
            PreserveLocal(existing);
            // Finish extraction and preservation while the original remains
            // addressable, then swap only two directories on the same volume.
            if(existing){
                Require(Verify(target)==installed,"插件版本在安装过程中发生改变");
                Move(target,previous);
            }
            Move(next,target);
            Console.WriteLine("已写入插件 "+build);
        }catch{
            if(!Directory.Exists(target)&&Directory.Exists(previous))Move(previous,target);
            throw;
        }
        Finish();
        if(restore)Console.WriteLine("已优先保留当前配置与日志，历史配对记录留在备份。若使用 Exchange 请重新配对。");
        Console.WriteLine("请在兼容的 Stellaris 社区启动器中自行启用插件和 DLL 加载。安装程序未更改启动器或 DSH 设置。");
    }
    public static int Main(string[] args){
        try{
            if(!Console.IsOutputRedirected)Console.OutputEncoding=Utf8;
            using(var mutex=new Mutex(false,@"Local\StellarisAIPlayer-Unified-Install")){
                try{Require(mutex.WaitOne(0),"另一个插件安装程序正在运行。");}catch(AbandonedMutexException){}
                try{new InstallPlugin().Install(args);}finally{mutex.ReleaseMutex();}
            }
            return 0;
        }catch(Exception e){
            Console.Error.WriteLine("安装未完成。请保留原目录及暂存目录。"+e.Message);
            Console.Error.WriteLine("若安装中断，可在关闭游戏后用 --recover 恢复原插件。");
            return 1;
        }finally{
            if(args.Length==0&&!Console.IsInputRedirected){Console.WriteLine("按回车关闭窗口。");Console.ReadLine();}
        }
    }
}
