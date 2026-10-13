'use strict';
const $ = id => document.getElementById(id);
const labels = {no_baseline:'未配置基线',waiting_snapshot:'等待快照',consistent:'配置一致',drift:'存在差异'};
let devices=[], selected=null, reachable=false, saving=false, draft=null, message='', messageError=false, revision=0;
function el(tag,text,cls){const n=document.createElement(tag);if(text!==undefined)n.textContent=text;if(cls)n.className=cls;return n;}
function badge(text,cls){return el('span',text,'badge '+cls);}
async function request(path,options={}) {
  const controller=new AbortController(), timer=setTimeout(()=>controller.abort(),4500);
  try {
    const response=await fetch(path,{...options,signal:controller.signal,cache:'no-store'});
    const data=await response.json();
    if(!response.ok)throw new Error(data.error||`HTTP ${response.status}`);
    return data;
  } finally {clearTimeout(timer);}
}
function accept(data){
  if(!Array.isArray(data.devices))throw new Error('服务端返回了无效设备数据');
  devices=data.devices; reachable=true;$('error').hidden=true;
  $('connection').textContent='● 已连接 · 最近刷新 '+new Date().toLocaleTimeString();
}
function render(){
  $('online').textContent=devices.filter(d=>d.online).length;
  $('offline').textContent=devices.filter(d=>!d.online).length;
  $('drift').textContent=devices.filter(d=>d.diagnosis==='drift').length;
  $('count').textContent=devices.length+' 台';
  const list=$('devices');list.replaceChildren();
  const filtered=devices.filter(d=>d.device_id.toLowerCase().includes($('search').value.toLowerCase()));
  if(!filtered.length)list.append(el('div',devices.length?'没有匹配的设备':'等待 Agent 注册…','empty'));
  for(const d of filtered){
    const row=el('button',undefined,'device'+(selected===d.device_id?' selected':''));
    row.append(el('b',d.device_id),badge(d.online?'在线':'离线',d.online?'online':''),badge(labels[d.diagnosis],d.diagnosis),el('small','最后上报 '+d.last_seen));
    row.onclick=()=>{if(saving)return;selected=d.device_id;draft=null;message='';render();};list.append(row);
  }
  if(!selected&&devices.length){selected=devices[0].device_id;render();return;}
  const d=devices.find(d=>d.device_id===selected), detail=$('detail');
  // Preserve focus, selection, draft and scroll while the two-second polling replaces details.
  const active=document.activeElement, editing=active&&active.id==='dns';
  const selection=editing?[active.selectionStart,active.selectionEnd]:null;
  detail.replaceChildren();
  if(!d){detail.append(el('div',selected?'此离线记录已被淘汰，请选择其他设备。':'等待设备接入。Agent 注册后会自动出现在这里。','empty'));return;}
  const title=el('div',undefined,'section-title');title.append(el('h2',d.device_id,'detail-heading'),badge(d.online?'在线':'离线',d.online?'online':''));detail.append(title);
  detail.append(el('div',!reachable?'管理服务不可达：以下为浏览器最后一次读取的数据，在线状态尚未核实。':d.online?'当前连接的数据。不同采集项按各自上报周期更新。':'设备已离线：以下为断开前最后收到的数据，不代表当前设备状态。','notice'+(!d.online?' offline':'')));
  detail.append(el('h3','运行状态'));
  if(!d.status)detail.append(el('p','尚未收到状态上报。'));
  else {
    const s=d.status,metrics=el('div',undefined,'metrics');
    const values=[['CPU 使用率',s.cpu.toFixed(2)+'%'],['内存使用率',s.memory.toFixed(2)+'%'],['磁盘使用率',s.disk.toFixed(2)+'%'],['温度',s.temperature===-1?'采集不可用':s.temperature.toFixed(1)+' °C'],['运行时长',Math.floor(s.uptime_seconds/3600)+'h '+Math.floor(s.uptime_seconds%3600/60)+'m'],['运行秒数',String(s.uptime_seconds)]];
    for(const [name,value] of values){const m=el('div',undefined,'metric');m.append(el('span',name),el('strong',value));metrics.append(m);}
    detail.append(metrics,el('p','状态接收时间 '+s.received_at,'timestamp'));
  }
  detail.append(el('h3','网络配置快照'));
  if(!d.config)detail.append(el('p','尚未收到配置快照。'));
  else {const c=d.config;
    detail.append(el('div',`主机名：${c.hostname}　默认出口：${c.default_route_dev||'无'}　默认网关：${c.default_route_via||'无'}`,'network-info'),el('div','实际 DNS（有序）：'+(c.dns.join(' → ')||'空列表'),'network-info'));
    detail.append(table(['接口','状态','IPv4'],c.interfaces.map(n=>[n.name,n.up?'UP':'DOWN',n.ipv4||'无 IPv4'])));
    detail.append(el('p','快照接收时间 '+c.received_at+' · 设备采集时间 '+new Date(c.collected_at_epoch_seconds*1000).toLocaleString(),'timestamp'));
  }
  const diag=el('div',undefined,'section-title');diag.append(el('h3','配置差异'),badge(labels[d.diagnosis],d.diagnosis));detail.append(diag);
  if(d.differences.length)detail.append(table(['字段','预期值','实际值'],d.differences.map(v=>[v.field,v.expected,v.actual]),'diff-table'));
  else detail.append(el('p',d.diagnosis==='consistent'?'最新快照与当前服务端基线一致。':d.diagnosis==='no_baseline'?'启动时未加载该设备的基线，无法比较或编辑预期 DNS。':'已加载基线，等待设备上报配置快照后比较。'));
  const editor=el('div',undefined,'dns-editor');editor.append(el('h3','编辑预期 DNS'),el('p','仅修改服务端的预期值，不修改设备真实 DNS、不下发配置、不覆盖基线文件。修改仅本次服务运行有效，重启后重新加载文件基线。','footnote'));
  if(d.expected_dns!==null){
    const label=el('label','每行一个 IPv4 / IPv6 地址，顺序参与比较；最多 8 项，留空表示空列表。');label.htmlFor='dns';
    const input=el('textarea');input.id='dns';input.spellcheck=false;input.value=draft===null?d.expected_dns.join('\n'):draft;input.disabled=saving;
    input.oninput=()=>{draft=input.value;message='';const feedback=$('save-result');if(feedback)feedback.textContent='';};
    const button=el('button',saving?'正在保存…':'保存预期 DNS');button.id='save-dns';button.disabled=!reachable||saving;
    button.onclick=()=>save(d.device_id,input.value);
    const actions=el('div',undefined,'actions'), feedback=el('span',message,'feedback'+(messageError?' failure':''));feedback.id='save-result';feedback.setAttribute('role','status');actions.append(button,feedback);editor.append(label,input,actions);
  }
  detail.append(editor);
  if(editing&&$('dns')&&!saving){$('dns').focus({preventScroll:true});$('dns').setSelectionRange(...selection);}
}
function table(headers,rows,cls=''){const t=el('table',undefined,cls),head=el('thead'),hr=el('tr'),body=el('tbody');for(const h of headers)hr.append(el('th',h));head.append(hr);for(const row of rows){const tr=el('tr');for(const cell of row)tr.append(el('td',cell));body.append(tr);}t.append(head,body);return t;}
async function save(id,value){
  revision++;saving=true;draft=value;message='';render();
  try {
    const normalized=value.trim().split(/\r?\n/).map(s=>s.trim()).join('\n');
    const data=await request('/api/expected-dns',{method:'POST',headers:{'Content-Type':'text/plain; charset=utf-8','X-Management-Request':'1'},body:id+'\n'+normalized});
    accept(data);draft=null;message='已在服务端内存生效，并按最新快照重新比较。';messageError=false;
  } catch(e){message='保存未确认：'+e.message+'。请核对当前预期值后重试。';messageError=true;}
  finally{revision++;saving=false;render();}
}
async function poll(){
  const startedRevision=revision;
  if(!saving){
    try{const data=await request('/api/devices');if(startedRevision===revision)accept(data);}
    catch(e){if(startedRevision===revision){reachable=false;$('connection').textContent='● 管理服务不可达';$('error').textContent='无法刷新设备数据：'+e.message+'。正在自动重试；以下数据可能已过期。';$('error').hidden=false;}}
    if(startedRevision===revision)render();
  }
  setTimeout(poll,2000);
}
$('search').addEventListener('input',render);
poll();
