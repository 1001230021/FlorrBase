// The only persistent external reference is a read-only directory handle.
// Never enumerate server paths or send filenames or recording bytes to the bridge.
async function preferredFolder(value) {
  const db=await new Promise((resolve,reject)=>{
    const req=indexedDB.open("fbt-replay",1);
    req.onupgradeneeded=()=>req.result.createObjectStore("settings");
    req.onerror=()=>reject(req.error);
    req.onsuccess=()=>resolve(req.result);
  });
  try {
    return await new Promise((resolve,reject)=>{
      const tx=db.transaction("settings",value===undefined?"readonly":"readwrite");
      const store=tx.objectStore("settings");
      const req=value===undefined?store.get("folder"):value?store.put(value,"folder"):store.delete("folder");
      tx.oncomplete=()=>resolve(req.result);
      tx.onabort=()=>reject(tx.error);
    });
  } finally { db.close(); }
}

function size(bytes) {
  return bytes>=1048576?(bytes/1048576).toFixed(2)+" MB":Math.ceil(bytes/1024)+" KB";
}

function recorded(file) {
  const stamp=/^world-\d+-(\d{17}|\d{19})\.fbtdemo$/.exec(file.name)?.[1];
  return stamp ? Number(stamp)/(stamp.length===17?10000:1000000) : 0;
}

export function createReplayLibrary(panel,openFile,preview,play,format) {
  const box=document.createElement("section");
  box.className="demo-library";
  box.innerHTML=`
    <header><b>录像库</b><button class="builtin">默认目录</button><button class="choose">选择文件夹</button>
      <button class="single">打开文件</button></header>
    <div class="demo-browser"><div class="folder-bar"><span></span><button title="刷新目录" aria-label="刷新目录">↻</button></div>
      <div class="demo-list"></div></div>
    <div class="demo-detail"><div class="demo-cover"><canvas width="800" height="450"></canvas>
      <span role="status"></span></div><b></b><dl></dl>
      <footer><button class="save">存入默认目录</button><button class="import">导入录像</button><button class="watch">▶　播放</button></footer></div>`;
  panel.append(box);
  const find=s=>box.querySelector(s);
  const list=find(".demo-list"),cover=find("canvas"),status=find("[role=status]"),details=find("dl");
  const watch=find(".watch"),save=find(".save"),folder=find(".folder-bar span");
  const fallback=document.createElement("input");
  fallback.type="file";fallback.multiple=true;fallback.webkitdirectory=true;
  let current=null,selected=null,revision=0,defaultDir=null;
  const busy=flag=>{box.inert=flag;};
  function reset(message) {
    watch.disabled=save.disabled=true;
    selected=null;
    details.replaceChildren();
    find(".demo-detail b").textContent="";
    cover.hidden=true;
    status.textContent=message;
  }
  async function select(file,button) {
    for (const b of list.children) b.setAttribute("aria-pressed",String(b===button));
    reset("正在读取…");
    busy(true);
    try {
      const tape=await preview(file,cover);
      selected=file;
      status.textContent="";
      cover.hidden=false;
      find(".demo-detail b").textContent=file.name;
      const time=recorded(file);
      for (const [label,value] of [["地图",tape.name],["时长",format(tape.duration)],
          ["大小",size(file.size)],["帧数",tape.times.length],
          [time?"录制时间":"修改时间",new Date(time||file.lastModified).toLocaleString("zh-CN",{hour12:false})]]) {
        if(!file.lastModified && label==="修改时间") continue;
        const key=document.createElement("dt"),text=document.createElement("dd");
        key.textContent=label;text.textContent=value;
        details.append(key,text);
      }
      watch.disabled=false;
      save.disabled=!defaultDir || current===defaultDir;
    } catch(e) {reset(e.message)}
    finally {busy(false)}
  }
  function display(files) {
    reset("暂无录像");
    list.replaceChildren();
    files.sort((a,b)=>b.lastModified-a.lastModified);
    for (const f of files) {
      const b=document.createElement("button");
      const name=document.createElement("span"),meta=document.createElement("small");
      name.textContent=f.name.replace(/\.fbtdemo$/i,"");
      meta.textContent=size(f.size);
      b.title=f.name;
      b.append(name,meta);
      b.onclick=()=>select(f,b);
      list.append(b);
    }
    if (files.length) return select(files[0],list.firstChild);
  }
  const accepts=f=>/\.fbtdemo$/i.test(f.name);
  async function example(token) {
    try {
      const res=await fetch("./assets/control.jsonl");
      if(!res.ok) throw Error("示例不可用");
      const blob=await res.blob();
      if(token===revision) display([new File([blob],"团队占点赛.fbtdemo",{lastModified:0})]);
    } catch {if(token===revision) reset("暂无录像")}
  }
  const importer=document.createElement("input");
  importer.type="file";
  importer.accept=".fbtdemo";
  find(".import").onclick=()=>importer.click();
  importer.onchange=async()=>{
    const file=importer.files[0];
    importer.value="";
    if(!file) return;
    ++revision;
    busy(true);
    try {
      if(!accepts(file) || file.size>134217792) throw Error("请选择不超过 128 MB 的 .fbtdemo");
      openWorldDemo(await file.text());
      await saveFile(file);
      await browse(defaultDir);
    } catch(e) {status.textContent=e.message}
    finally {busy(false)}
  };
  async function browse(dir,request=false) {
    const token=++revision;
    current=dir;folder.textContent=dir?.name || "Demos";
    save.hidden=!defaultDir || dir===defaultDir;
    find(".import").hidden=!defaultDir || dir!==defaultDir;
    list.replaceChildren();
    reset("正在读取…");
    try {
      if (!dir) return example(token);
      if (dir!==defaultDir && await dir.queryPermission()!=="granted" &&
          (!request || await dir.requestPermission()!=="granted")) {
        if (token!==revision) return;
        reset("需要读取权限");
        const allow=document.createElement("button");
        allow.textContent="允许读取";allow.onclick=()=>browse(dir,true);list.append(allow);
        return;
      }
      const files=[];
      for await (const entry of dir.values()) {
        if(token!==revision) return;
        if(entry.kind==="file" && accepts(entry)) files.push(await entry.getFile());
      }
      if(token===revision && !files.length && dir===defaultDir) return example(token);
      if(token===revision) return display(files);
    } catch(e) {if(token===revision) reset(e.message)}
  }
  fallback.onchange=()=>{
    ++revision;current=null;
    const files=Array.from(fallback.files);
    folder.textContent=files[0]?.webkitRelativePath.split("/")[0] || "Demos";
    save.hidden=!defaultDir;
    find(".import").hidden=true;
    display(files.filter(accepts));
    fallback.value="";
  };
  find(".folder-bar button").onclick=()=>current?browse(current,true):fallback.click();
  find(".single").onclick=()=>openFile();
  find(".choose").onclick=async()=>{
    if (!window.showDirectoryPicker) return fallback.click();
    try {
      const dir=await showDirectoryPicker({id:"fbt-demos",mode:"read"});
      browse(dir);
      preferredFolder(dir).catch(()=>{folder.title="本次会话有效"});
    } catch(e) {if(e.name!=="AbortError") fallback.click()}
  };
  find(".builtin").onclick=()=>{
    preferredFolder(null).catch(()=>{folder.title="本次会话有效"});
    browse(defaultDir);
  };
  async function saveFile(file) {
    for await(const key of defaultDir.keys()) if(key===file.name) throw Error("同名录像已存在");
    const handle=await defaultDir.getFileHandle(file.name,{create:true});
    try {await file.stream().pipeTo(await handle.createWritable())}
    catch(e) {await defaultDir.removeEntry(file.name);throw e}
  }
  save.onclick=async()=>{
    busy(true);
    try {
      await saveFile(selected);
      save.disabled=true;status.textContent="已保存";
    } catch(e) {status.textContent=e.message}
    finally {busy(false)}
  };
  watch.onclick=()=>play();
  save.hidden=find(".import").hidden=true;
  reset("正在读取…");
  async function init(){
    try {
      const root=await navigator.storage.getDirectory();
      defaultDir=await root.getDirectoryHandle("Demos",{create:true});
    } catch {save.hidden=true}
    const dir=await preferredFolder().catch(()=>null);
    if(!revision) browse(dir || defaultDir);
  }
  init();
  return {
    cancel(){++revision;reset("");},
    reopen(){if(current || !list.children.length) browse(current);else reset("请选择录像")}
  };
}
