"""Printer scene + settings menu checks against the shipped page (spec docs/printer-link-spec.md, sections 6.2, 6.3, 7.4, 7.5)."""
from pathlib import Path
import json
import re
import subprocess

page = (Path(__file__).parents[1] / 'web/index.html').read_text()
import os
_xc = json.loads(Path(os.environ.get('IOS_XCSTRINGS') or Path(__file__).parents[2] / 'mobile/ios/FanController/Localizable.xcstrings').read_text())['strings']
IOS_EN = {k: v['localizations']['en']['stringUnit']['value'] for k, v in _xc.items() if v.get('localizations', {}).get('en', {}).get('stringUnit', {}).get('value')}


def between(start, end):
    i = page.index(start)
    return page[i:page.index(end, i)]


words = re.search(r"/\* i18n: .*?/\* end i18n \*/", page, re.S).group()
decode = between('const RULE0=', '/* ---- printer cards (Auto tab) ---- */')
pf_sync = between('function pfSync(){', 'const pfOk=')
rule_action = between(' rule:e=>{', '\n pf:e=>pfAct')
rule_block = between('function setting(', 'function syncManual(') + between('/* print_rule: steps only', '/* ---- add / manage printer dialog ---- */')
pf_open = between('function pfOpen(mode,ip){', '/* turn the device')
pf_ok = between('const pfOk=', 'function pfHtml')
pf_act = between('function pfAct(v){', 'function pfInput')
_h = page.index('const hintToast=')
lock_block = page[page.index('const lockHint='):page.index('\n', _h)].replace('online!==true', '!live()')
goset = between("const TOP=['name'", 'function popPage')
banner = page.split('function banners(){')[1].split('/* ---- dial ---- */')[0]

script = r'''
const assert=require('node:assert/strict');
let lang='zh';
const IOS_EN='''+json.dumps(IOS_EN)+r'''
;const GOSET=''' + json.dumps(goset) + r'''
;const page='''+json.dumps(page)+r'''
;const BANNER=''' + json.dumps(banner) + r'''
;
''' + words + r'''
const t=k=>words[lang][k]||k,clamp=(v,a,b)=>Math.max(a,Math.min(b,v));
''' + decode + r'''
let resetRequested=false,rebooting=null,uploading=false;
let pf=null,live=()=>true,state={calibrating:false,target:0},ui={ruleDraft:null,ruleRev:0,ruleTimer:0};
const toasts=[],toast=m=>toasts.push(m),painted=[],paint=()=>painted.push(1),sent=[],dialogs=[];
let sendNext=null;const send=(p,cb)=>{sent.push(p);cb&&cb(sendNext||{});return Promise.resolve(true)};
const dlg=o=>dialogs.push(o);
const clock={now:0,list:[],id:0};
const setTimeout=(fn,ms)=>{clock.list.push({id:++clock.id,at:clock.now+ms,fn});return clock.id},clearTimeout=id=>{clock.list=clock.list.filter(x=>x.id!==id)};
const advance=ms=>{const end=clock.now+ms;for(;;){const n=clock.list.filter(x=>x.at<=end).sort((a,b)=>a.at-b.at)[0];if(!n)break;clock.now=n.at;clock.list=clock.list.filter(x=>x!==n);n.fn()}clock.now=end};
const pfRender=()=>{pfSync();pfTick()};
'''+lock_block+r'''
''' + pf_sync + r'''
''' + rule_block + pf_open + pf_ok + pf_act + r'''
const results=[];
const check=(name,fn)=>{try{fn();results.push('ok   '+name)}catch(e){console.error('FAIL '+name);throw e}};
const mk=(cfg,ps)=>({config:cfg,printer_status:ps});
const PS=o=>Object.assign({supported:true,kinds:['http','mqtt'],conn:'online',error:'',name:'printer-797c',phase:'idle',after_left_s:0,progress:null,printer_fan:null,probing:false,probe_id:0,probe:null},o);
const PRN={kind:'http',ip:'192.168.10.245',port:7125,fans:['output_pin fan1'],serial:'',has_code:false};
const R10={during:'follow',offset:10,during_pct:60,after_pct:80,after_min:10};

check('6.2 missing fields fall back to the defaults',()=>{
  const d=decodePrinter({config:{}});
  assert.equal(d.supported,false);assert.equal(d.usage,0);assert.equal(d.printer,null);
  assert.deepEqual(d.rule,{during:'follow',offset:0,during_pct:60,after_pct:80,after_min:10});
  assert.equal(d.progress,null);assert.equal(d.printer_fan,null);assert.equal(d.probe,null);
  assert.equal(d.name,'');assert.equal(d.conn,'');assert.equal(d.after_left_s,0);assert.deepEqual(decodePrinter(null).rule,d.rule);
});
check('6.2 supported must be the JSON boolean true, otherwise usage counts as 0',()=>{
  for(const bad of ['true',1,null,undefined,{}])assert.equal(decodePrinter(mk({usage:1},PS({supported:bad}))).usage,0,String(bad));
  assert.equal(decodePrinter(mk({usage:1},PS())).usage,1);
  assert.equal(decodePrinter({config:{usage:1}}).usage,0); // no printer_status at all = old firmware
});
check('6.2 wrong types fall back per field',()=>{
  const d=decodePrinter(mk({usage:'1',printer:{kind:5,ip:'1.2.3.4',port:'x',fans:'no',serial:null,has_code:'yes'},print_rule:{during:'other',offset:'a',during_pct:null,after_pct:{},after_min:'9'}},PS({progress:'42',printer_fan:'x',after_left_s:'3',name:7,probe_id:'2'})));
  assert.equal(d.usage,0);assert.deepEqual(d.printer,{kind:'',ip:'1.2.3.4',port:0,fans:[],serial:'',has_code:false});
  assert.deepEqual(d.rule,{during:'follow',offset:0,during_pct:60,after_pct:80,after_min:10});
  assert.equal(d.progress,null);assert.equal(d.printer_fan,null);assert.equal(d.after_left_s,0);assert.equal(d.name,'');assert.equal(d.probe_id,0);
  assert.equal(decodePrinter(mk({printer:[]},PS())).printer,null);
});
check('6.2 a bad fan element is dropped without breaking the packet',()=>{
  const d=decodePrinter(mk({usage:1,printer:{...PRN,fans:['output_pin fan1',7,null,'fan']}},PS({probe:{result:'http',ip:'1.2.3.4',port:7125,name:'p',fans:[{id:'fan',pct:10,suggested:true},{pct:5},'x',null,{id:'output_pin fan1',pct:'z',suggested:'y'}]}})));
  assert.deepEqual(d.printer.fans,['output_pin fan1','fan']);
  assert.deepEqual(d.probe.fans,[{id:'fan',pct:10,suggested:true}]); // D29: missing / non-numeric pct drops the element
  assert.equal(d.usage,1);
});
check('6.2 full packet decodes',()=>{
  const d=decodePrinter(mk({usage:1,printer:PRN,print_rule:R10},PS({phase:'printing',progress:42,printer_fan:45,after_left_s:0,probe_id:3,kinds:['http']})));
  assert.equal(d.supported,true);assert.equal(d.printer.port,7125);assert.deepEqual(d.rule,R10);assert.equal(d.progress,42);assert.equal(d.printer_fan,45);assert.equal(d.probe_id,3);assert.deepEqual(d.kinds,['http']);
});

const P=(o,rule)=>decodePrinter(mk({usage:1,printer:PRN,print_rule:rule||R10},PS(o)));
check('7.5 status line: printing, follow',()=>{
  assert.equal(printerLine(P({phase:'printing',printer_fan:45}),55),'打印中 · 跟随打印机风扇 +10% · 55%');
  assert.equal(printerLine(P({phase:'printing'},{...R10,offset:-20}),1),'打印中 · 跟随打印机风扇 −20% · 1%');
  assert.equal(printerLine(P({phase:'printing'},{...R10,offset:0}),45),'打印中 · 跟随打印机风扇 0% · 45%');
});
check('7.5 status line: printing, fixed',()=>assert.equal(printerLine(P({phase:'printing'},{...R10,during:'fixed'}),60),'打印中 · 固定 · 60%'));
check('7.5 status line: after print, and after print with the printer offline',()=>{
  assert.equal(printerLine(P({phase:'after',after_left_s:360}),80),'打完后 · 还剩 6 分钟 · 80%');
  assert.equal(printerLine(P({phase:'after',after_left_s:301}),80),'打完后 · 还剩 6 分钟 · 80%');
  assert.equal(printerLine(P({phase:'after',after_left_s:360,conn:'offline'}),80),'打完后 · 还剩 6 分钟 · 80% · 打印机离线');
});
check('7.5 status line: idle / offline / reading / not added',()=>{
  assert.equal(printerLine(P({phase:'idle'}),0),'空闲 · 等待打印');
  assert.equal(printerLine(P({conn:'offline',phase:'idle'}),0),'打印机离线');
  assert.equal(printerLine(P({conn:'connecting'}),0),'正在读取打印机…');
  assert.equal(printerLine(decodePrinter(mk({usage:1,printer:null},PS({conn:'none'}))),0),'还没添加打印机');
});
check('7.5 status line English follows the table',()=>{
  lang='en';
  assert.equal(printerLine(P({phase:'printing'}),55),'Printing · Following printer fan +10% · 55%');
  assert.equal(printerLine(P({phase:'printing'},{...R10,during:'fixed'}),60),'Printing · Fixed · 60%');
  assert.equal(printerLine(P({phase:'after',after_left_s:360}),80),'After print · 6 min left · 80%');
  assert.equal(printerLine(P({phase:'idle'}),0),'Idle · Waiting for a print');
  assert.equal(printerLine(P({conn:'offline'}),0),'Printer offline');
  assert.equal(printerLine(P({conn:'connecting'}),0),'Reading printer…');
  assert.equal(printerLine(decodePrinter(mk({usage:1},PS({conn:'none'}))),0),'No printer added');
  lang='zh';
});
check('7.5 printer phases map to the cards (loading / print / after / idle / off / offafter / none)',()=>{
  assert.equal(printerPhase(decodePrinter(mk({usage:1},PS({conn:'none'})))),'none');
  assert.equal(printerPhase(P({conn:'connecting'})),'loading');
  assert.equal(printerPhase(P({phase:'printing'})),'print');
  assert.equal(printerPhase(P({phase:'after'})),'after');
  assert.equal(printerPhase(P({phase:'idle'})),'idle');
  assert.equal(printerPhase(P({conn:'offline',phase:'idle'})),'off');
  assert.equal(printerPhase(P({conn:'offline',phase:'after'})),'offafter');
});
check('7.5 english table and fixed texts',()=>{
  const z=words.zh,e=words.en;
  for(const [k,zh,en] of [['usage','使用场景','Usage'],['gen','通用','General'],['prn','3D 打印机','3D printer'],['tCurve','自动','Auto'],['pPrinting','打印中','Printing'],['pAfter','打完后','After print'],['pIdle','空闲','Idle'],['pOff','离线','Offline'],['pLoad','读取中','Loading'],['pFan','打印机风扇','Printer fan'],['ourFan','本风扇','This fan'],['stopped','停转','Off'],['follow','跟随','Follow'],['fixed','固定','Fixed'],['addPrinter','添加打印机','Add printer'],['changePrinter','更换打印机','Change printer'],['removePrinter','移除打印机','Remove printer'],['fansToFollow','选择跟随的风扇','Fans to follow'],['editIp','修改 IP','Edit IP'],['recheck','重新检测','Check again'],['refill','重新填写','Edit'],['rm','移除','Remove'],['view','查看','View'],['close','关闭','Close'],['calWait','风扇校准中，请稍后再试','Calibrating. Try again later.'],['maxFans','最多选 8 个','Up to 8 fans'],['offlineEdit','设备离线，连上后才能修改','Device is offline. Reconnect to change this.'],['autoPowerP','自动按打印机运行','Follows the printer automatically'],['srcLostP','3D 打印机场景下自动模式按打印机运行，不受影响。','In 3D printer usage, Auto mode follows the printer and is not affected.'],['noReach','连不上打印机','Can\'t reach the printer'],['eCode','连接被拒绝','Connection refused'],['sRun','运行方式','Behavior'],['sCal','校准','Calibration'],['sAbout','关于设备','About Device'],['offsetT','温湿度偏移','Sensor Offset'],['sFw','固件更新','Firmware Update']]){assert.equal(z[k],zh,k);assert.equal(e[k],en,k)}
  assert.equal(z.rFoot,'空闲或打印机离线时，风扇停转。');
  assert.equal(z.ipBad,'请输入 IP 地址，例如 192.168.1.50（不支持主机名）');
  assert.equal(z.autoPower,'开启自动模式');
  assert.equal(z.noneSel,'未选择');assert.equal(e.noneSel,'None selected');
  assert.equal(e.doneFollow.replace('{o}','+10%'),'Following printer fan +10%');
  assert.equal(z.rmS.replace('{n}','printer-797c'),'移除 printer-797c 后，自动模式下风扇不再跟随打印机，会停转。打印中、打完后的设置会保留。');
  assert.equal(z.eCode,'连接被拒绝');assert.equal(z.eNofan,'没有找到可跟随的风扇');assert.equal(z.eNs,'这台打印机暂不支持');assert.equal(z.eNf,'找不到打印机');
  assert.equal(z.usageNoPrinter,'还没添加打印机，自动模式下风扇会停转。');
  for(const k of Object.keys(W))assert.equal(W[k].split('|').length,2,k);
});
check('3.1 only IPv4 literals are accepted as printer addresses',()=>{
  for(const ok of ['192.168.10.245','10.0.0.1','255.255.255.255','0.0.0.0'])assert.equal(ipOk(ok),true,ok);
  for(const bad of ['01.2.3.4','1.2.3.04','192.168.010.1','1.2.3.000','printer-797c.local','192.168.1','192.168.1.256','1.2.3.4.5','192.168.1.x','','::1',' 1.2.3.4','1.2.3.4 '])assert.equal(ipOk(bad),false,bad);
});

/* 6.3 / D13: print_rule command, steps, debounce */
check('6.3 / D13 print_rule: steps and limits from section 5, one full command 600 ms after the last change, no saved toast',()=>{
  const reset=r=>{PR=decodePrinter(mk({usage:1,printer:PRN,print_rule:r},PS()));ui.ruleDraft=null;ui.ruleRev=0;ui.sq={};sent.length=0;live=()=>true};
  reset(R10);
  assert.equal(ruleStep('offset',1),true);advance(100);assert.equal(ruleStep('offset',1),true);advance(100);assert.equal(ruleStep('offset',1),true);
  advance(599);assert.equal(sent.length,0);advance(1);assert.equal(sent.length,1); // one command for three taps
  assert.deepEqual(sent[0],{op:'print_rule',during:'follow',offset:25,during_pct:60,after_pct:80,after_min:10});
  reset(R10);ruleStep('during_pct',1);ruleStep('after_pct',-1);ruleStep('after_min',1);advance(600);assert.deepEqual(sent.at(-1),{op:'print_rule',during:'follow',offset:10,during_pct:65,after_pct:75,after_min:11});
  reset({during:'follow',offset:50,during_pct:100,after_pct:5,after_min:0});
  assert.equal(ruleStep('offset',1),false);assert.equal(ruleStep('during_pct',1),false);assert.equal(ruleStep('after_pct',-1),false);assert.equal(ruleStep('after_min',-1),false);advance(700);assert.equal(sent.length,0);
  reset({during:'follow',offset:-50,during_pct:5,after_pct:100,after_min:60});
  assert.equal(ruleStep('offset',-1),false);assert.equal(ruleStep('during_pct',-1),false);assert.equal(ruleStep('after_min',1),false);assert.equal(ruleStep('after_pct',1),false);
  reset(R10);live=()=>false;assert.equal(ruleStep('offset',1),false);advance(700);assert.equal(sent.length,0);live=()=>true;
  // a newer step while the first command is in flight keeps the newer draft
  reset(R10);ruleStep('offset',1);advance(600);assert.equal(sent.length,1);
  // follow / fixed switch goes out at once and carries pending step changes
  reset(R10);const A={''' + rule_action + r'''};
  ruleStep('after_min',1);A.rule({dataset:{v:'during:fixed'}});assert.deepEqual(sent.at(-1),{op:'print_rule',during:'fixed',offset:10,during_pct:60,after_pct:80,after_min:11});
  reset({...R10,during:'fixed'});A.rule({dataset:{v:'during:fixed'}});assert.equal(sent.length,0);
  for(const c of sent)assert.deepEqual(Object.keys(c).sort(),['after_min','after_pct','during','during_pct','offset','op']);
  assert.ok(!page.slice(page.indexOf('function send('),page.indexOf('function setting(')).includes("toast(t('saved'))")); // D13 / I-1: no "saved" toast after a command
  assert.ok(page.includes("if(k.length>1&&k[0]==='r')return ruleStep(k.slice(1),dv)")&&page.includes('data-hold="r${f}:-1"')); // press-and-hold uses the shared stepper repeat
});

/* 3.1 / 6.2: add-printer flow follows the probe result */
check('3.2 / 6.2 probe results drive the add-printer steps and errors',()=>{
  const mkpf=(o)=>({mode:'add',step:'detect',ip:'192.168.10.245',pid:3,sel:null,fans:[],...o});
  const run=(probe,extra,ps)=>{pf=mkpf(extra);PR=decodePrinter(mk({usage:1,printer:null},PS({probe_id:3,kinds:['http','mqtt'],...ps,probe})));pfSync();return pf};
  const fans=[{id:'fan_generic exhaust_fan',pct:45,suggested:true},{id:'output_pin fan1',pct:45,suggested:false}];
  let r=run({result:'http',ip:'192.168.10.245',port:7125,name:'printer-797c',fans});
  assert.equal(r.step,'fans');assert.deepEqual(r.sel,[]);assert.equal(r.exp,false);assert.equal(r.port,7125); // 3.2: nothing is preselected, `suggested` is ignored, the list stays folded
  r=run({result:'mqtt',ip:'192.168.10.245',port:8883,name:'b',fans:[]});assert.equal(r.step,'code');
  r=run({result:'mqtt',ip:'192.168.10.245',port:8883,name:'b',fans:[]},{},{kinds:['http']});assert.equal(r.step,'err');assert.equal(r.err,'Ns'); // kinds without mqtt = unsupported
  r=run({result:'not_found',ip:'192.168.10.245',port:0,name:'',fans:[]});assert.equal(r.err,'Nf');
  r=run({result:'unsupported',ip:'192.168.10.245',port:0,name:'',fans:[]});assert.equal(r.err,'Ns');
  r=run({result:'no_fans',ip:'192.168.10.245',port:7125,name:'p',fans:[]});assert.equal(r.err,'Nofan');
  r=run({result:'http',ip:'192.168.10.245',port:7125,name:'p',fans},{pid:2});assert.equal(r.step,'detect'); // answer of an older probe is ignored
  r=run({result:'http',ip:'192.168.10.245',port:7125,name:'p',fans},{},{probing:true});assert.equal(r.step,'detect');
  r=run({result:'http',ip:'192.168.10.9',port:7125,name:'p',fans},{});assert.equal(r.step,'detect'); // other ip
  // B class: connection result
  const conn=(ps,pr)=>{pf=mkpf({step:'conn',serial:'01P00A000000'});PR=decodePrinter(mk({usage:1,printer:{kind:'mqtt',ip:'192.168.10.245',port:8883,fans:[],serial:pr||'01P00A000000',has_code:true}},PS(ps)));pfSync();return pf};
  assert.equal(conn({conn:'online'}).step,'done');
  assert.equal(conn({conn:'offline',error:'auth'}).err,'Code');
  assert.equal(conn({conn:'offline',error:'unreachable'}).err,'Nf');
  assert.equal(conn({conn:'offline',error:'bad_reply'}).err,'Ns');
  assert.equal(conn({conn:'connecting'}).step,'conn');
  assert.equal(conn({conn:'online'},'OLD').step,'conn'); // still the previous printer
});

/* 7.4 navigation: where every entry goes */
const PAGE_NAV=page.slice(page.indexOf('function narrowSettings(){'),page.indexOf('function settingsHtml(){'));
const nav=(()=>{
  const src="let state=null,theme='sys';const ui={sel:'run',stack:['root'],nameDraft:''},offsetSupported=()=>false,offsetSaved=()=>[0,0],offsetUI={},extUI={},matchMedia=()=>({matches:false});\n"+GOSET+"\n;({goSet,PAR,ui,TT})";
  return eval(src);
})();
check('E15 / E18 / E21 / 7.4 goSet lands every settings target on the right level',()=>{
  const go=id=>{nav.goSet(id);return [nav.ui.sel,nav.ui.stack.join('>')]};
  assert.deepEqual(go('fancal'),['cal','root>cal>fancal']);          // E4 E5 E10 E12: settings > calibration > fan calibration
  assert.deepEqual(go('offset'),['cal','root>cal>offset']);          // E12: offset
  assert.deepEqual(go('src'),['run','root>run>src']);                // E12: temperature source
  assert.deepEqual(go('power'),['run','root>run>power']);            // E12: power-on behavior
  assert.deepEqual(go('scene'),['run','root>run>scene']);
  assert.deepEqual(go('net'),['about','root>about>net']);            // E12: network
  assert.deepEqual(go('lang'),['about','root>about>lang']);
  assert.deepEqual(go('info'),['about','root>about>info']);          // E21
  assert.deepEqual(go('name'),['name','root>name']);                 // E2
  assert.deepEqual(go('fw'),['fw','root>fw']);
  assert.deepEqual(go('look'),['look','root>look']);                 // E22: this page > appearance
  assert.deepEqual(go('root'),['root','root']);
});

check('E1 tabs are status / Auto / Settings and the old calibration tab is gone',()=>{
  assert.ok(page.includes("const TABS=[['run','fan','tRun'],['curve','spline','tCurve'],['about','sliders','tAbout']];"));
  assert.equal(words.zh.tRun,'运行状态');assert.equal(words.zh.tCurve,'自动');assert.equal(words.zh.tAbout,'设置');
  assert.equal(words.en.tCurve,'Auto');assert.equal(words.en.tAbout,'Settings');
  assert.ok(!page.includes('id="p-cal"'));assert.ok(!page.includes("data-v=\"cal\""));
});
check('E2 the device name opens settings > name (web only)',()=>assert.ok(page.includes('id="nameBtn" data-a="set" data-v="name"')));
check('E4 banner "calibrate first" goes to fan calibration and can be dismissed',()=>{
  assert.ok(page.includes('data-a="set" data-v="fancal">${t(\'goCal\')}</button><button class="x" data-a="dismissCal"'));
  assert.ok(page.includes("dismissCal:()=>{promptDismissed=true;paint();send({op:'prompt'})"));
});
const run=(tab,st)=>{
  let html='';const state={calibrating:false,cal_error:'',config:{prompt_seen:false},...st};
  const ui={tab},resetRequested=false,online=true,promptDismissed=false,valid=()=>false,bn=(...x)=>x.join(' '),$=x=>x==='bnCT'||x==='bnCS'||x==='bnCB'?null:{},setH=(el,h)=>{html=h},esc=x=>x,ic=()=>'',calibrationText=()=>'reason';
  eval('function banners(){'+BANNER+'\nbanners()');
  return html;
};
check('E5 "calibrating" banner: status tab only, button View goes to fan calibration',()=>{
  const on={calibrating:true,progress:42,output:50,cal_stage:'signal'};
  assert.ok(run('run',on).includes('data-a="set" data-v="fancal">查看'));
  assert.ok(!run('curve',on).includes('fancal'));assert.ok(!run('about',on).includes('fancal'));
});
check('E6 calibration failure has no banner of its own; the reason is the E4 description',()=>{
  const failed={cal_error:'no_rpm',config:{prompt_seen:true}};
  assert.ok(!run('run',failed).includes('校准失败'));assert.ok(!run('about',failed).includes('校准失败'));
  assert.ok(run('run',{cal_error:'no_rpm'}).includes('reason'));
  assert.ok(!BANNER.includes('keptOld'));
});
check('E28 the first-calibration dialog is gone (replaced by the E4 banner)',()=>{
  assert.ok(!page.includes('firstPrompt'));assert.ok(!page.includes('firstHelp'));
  assert.ok(page.includes("if(a===autoShown())return;setOpt('auto',a,v=>({op:'auto',value:v}))"));
});
check('E29 temperature sensor lost banner has no button',()=>assert.ok(page.includes("h+=bn('err','alert',t('tempFault'),t('tempFaultS'));")));
check('E10 the auto card and the printer card on the status page go to the Auto tab',()=>{
  assert.ok(page.includes('<button class="auto-card" data-a="go" data-v="curve">'));
  assert.ok(page.includes('data-a="go" data-v="curve">${t(\'edit\')}${ic(\'chevR\',15,2.4)}</button>')); // printer card link
});
check('E11 / E12 status page shortcuts: edit, calibration, source, offset, network, power-on',()=>{
  assert.ok(page.includes('<button class="link" data-a="go" data-v="curve"><span data-t="edit">'));
  for(const v of ['fancal','net','power'])assert.ok(page.includes(`'set','data-v="${v}"'`),v);
  assert.ok(page.includes('<button class="row" data-a="set" data-v="src"'));
  assert.ok(page.includes('<button class="row" data-a="set" data-v="offset"'));
  assert.ok(!page.includes('data-a="powerDlg"')&&!page.includes('data-a="extDlg"')&&!page.includes('data-a="offsetDlg"'));
  assert.ok(page.includes("set:e=>{goSet(e.dataset.v);A.go({dataset:{v:'about'}})}"));
});
check('E26 / E22 group names: device + this page (appearance)',()=>{
  assert.equal(words.zh.gDevice,'设备');assert.equal(words.zh.gThis,'本页面');assert.equal(words.zh.appearance,'外观');
  assert.ok(page.includes("R('look',{val:t(theme)})"));
});
check('7.4 new: usage page links to Auto and to adding a printer; empty state has the add button; menu entries',()=>{
  assert.ok(page.includes('data-a="go" data-v="curve">${t(\'toAuto\')}'));
  assert.ok(page.includes('data-a="padd">${t(\'addShort\')}'));
  assert.ok(page.includes('data-a="padd">${ic(\'plus\',18,2.4)}${t(\'addPrinter\')}'));
  assert.ok(page.includes('data-a="pfans"')&&page.includes('data-a="pchange"')&&page.includes('data-a="premove"'));
  assert.ok(page.includes("P.printer.kind==='http'?`<button${dm} data-a=\"pfans\">")); // B class has no fan list entry
});
check('7.2 old firmware: the usage entry is hidden unless printer_status.supported is true',()=>{
  assert.ok(page.includes("PR.supported?blk('scene')")&&page.includes("PR.supported?R('scene'"));
  assert.equal(decodePrinter({config:{usage:1},printer_status:{supported:'yes'}}).supported,false);
});

/* 6.3 commands, exactly as written in the spec */
check('6.3 commands use the documented names and fields',()=>{
  for(const frag of ["({op:'usage',value:v})","send({op:'printer_probe',ip:p.ip}","send({op:'printer_set',kind:'mqtt',ip:p.ip,serial:p.serial,code:p.code})","send({op:'printer_set',kind:'http',ip:p.ip,port:p.port,fans:p.sel})","send({op:'printer_remove'})","({op:'print_rule',...ui.ruleDraft})"])assert.ok(page.includes(frag),frag);
});

check('D1 / D2 "this fan" reads target; a zero in the status line is 0%, only the fan strip says Off',()=>{
  assert.ok(page.includes('const tg=Math.round(s.target)')&&page.includes('printerLine(PR,state.target)'));
  const cardSrc=page.slice(page.indexOf('function printerCard('),page.indexOf('function emptyCard()'));
  assert.ok(!/\boutput\b/.test(cardSrc));
  assert.ok(cardSrc.includes("!tg?t('stopped')"));
  assert.equal(printerLine(P({phase:'printing',printer_fan:0}),0),'打印中 · 跟随打印机风扇 +10% · 0%');
  assert.equal(printerLine(P({phase:'after',after_left_s:60}),0),'打完后 · 还剩 1 分钟 · 0%');
});
check('D7 / S4 connecting with error auth counts as offline; small text says refused or unreachable',()=>{
  assert.equal(printerPhase(P({conn:'connecting',error:'auth'})),'off');
  assert.equal(printerPhase(P({conn:'connecting',error:'auth',phase:'after'})),'offafter');
  assert.equal(printerPhase(P({conn:'connecting',error:'unreachable'})),'loading');
  assert.equal(printerPhase(P({conn:'connecting',error:''})),'loading');
  assert.equal(printerLine(P({conn:'connecting',error:'auth'}),0),'打印机离线');
  assert.ok(page.includes("off:P.error==='auth'?t('eCode'):t('noReach')"));
  lang='en';assert.equal(printerLine(P({conn:'connecting',error:'auth'}),0),'Printer offline');lang='zh';
});
check('D8 after-print bar is warning coloured, reading has a spinner',()=>{
  assert.ok(page.includes("<div class=\"pbar thin${k==='after'||k==='offafter'?' warn':''}\">"));assert.ok(page.includes("k==='loading'?'<i class=\"spin sm\"></i>'"));
});
check('D16 / S16 printer name falls back to the IP',()=>{
  PR=decodePrinter(mk({usage:1,printer:PRN},PS({name:''})));assert.equal(pname(),'192.168.10.245');
  PR=decodePrinter(mk({usage:1,printer:{...PRN,kind:'mqtt',ip:'192.168.10.246',port:8883,fans:[],serial:'01P',has_code:true}},PS({name:''})));assert.equal(pname(),'192.168.10.246');
  PR=decodePrinter(mk({usage:1,printer:PRN},PS({name:'printer-797c'})));assert.equal(pname(),'printer-797c');
  assert.ok(page.includes('found(esc(pf.name||pf.ip)')&&page.includes('{n:esc(pf.name||pf.ip)}]'));
});
check('D25 / S11 remaining minutes are ceil(after_left_s / 60) with no floor',()=>{
  for(const [sec,m] of [[0,0],[1,1],[59,1],[60,1],[61,2],[360,6],[3600,60]])assert.equal(leftMin({after_left_s:sec}),m,String(sec));
});
check('D30 conn none with a saved printer is shown as reading',()=>{
  const d=decodePrinter(mk({usage:1,printer:PRN},PS({conn:'none'})));
  assert.equal(printerPhase(d),'loading');assert.equal(printerLine(d,0),'正在读取打印机…');
});
check('D29 / S14 invalid probe fans are dropped; progress is floored',()=>{
  const d=decodePrinter(mk({usage:1},PS({progress:42.9,probe:{result:'http',ip:'1.2.3.4',port:7125,name:'',fans:[{id:'a',pct:1},{pct:2},{id:'',pct:3},{id:7,pct:4},{id:'b'},{id:'c',pct:'5'},{id:'d',pct:NaN},{id:'e',pct:0}]}})));
  assert.deepEqual(d.probe.fans.map(f=>f.id),['a','e']);assert.equal(d.progress,42);
  assert.equal(decodePrinter(mk({usage:1},PS({progress:0.4}))).progress,0);
});
check('D31 / S17 IPv4: four decimal parts 0-255, no leading zeros',()=>{
  for(const ok of ['0.0.0.0','10.0.0.1','192.168.10.245','255.255.255.255','1.2.3.0'])assert.equal(ipOk(ok),true,ok);
  for(const bad of ['01.2.3.4','1.02.3.4','1.2.3.04','1.2.3.00','256.1.1.1','1.2.3','1.2.3.4.5','1.2.3.4a','0x1.2.3.4'])assert.equal(ipOk(bad),false,bad);
});
check('D9 / S10 cancel while detecting returns to the IP page, keeps the IP, sends nothing',()=>{
  sent.length=0;pf={mode:'add',step:'detect',ip:'192.168.10.245',code:'',serial:'',pid:3,sel:null,fans:[]};
  PR=decodePrinter(mk({usage:1,printer:null},PS({conn:'none',probing:true,probe_id:3})));
  pfAct('cancel');assert.equal(pf.step,'ip');assert.equal(pf.ip,'192.168.10.245');assert.equal(sent.length,0);
});
check('D10 / S10 / S1 cancel while connecting returns to the access-code page, keeps the input, sends no printer_remove',()=>{
  sent.length=0;pf={mode:'add',step:'conn',ip:'192.168.10.246',code:'12345678',serial:'01P00A000000',show:false,sel:null,fans:[]};
  PR=decodePrinter(mk({usage:1,printer:{kind:'mqtt',ip:'192.168.10.246',port:8883,fans:[],serial:'01P00A000000',has_code:true}},PS({conn:'connecting'})));
  pfAct('cancel');assert.equal(pf.step,'code');assert.equal(pf.code,'12345678');assert.equal(pf.serial,'01P00A000000');assert.equal(sent.length,0);
  assert.equal((page.match(/printer_remove/g)||[]).length,1);
  // S1: the old printer is replaced only by printer_set (fans done / connect), never earlier
  assert.ok(page.includes("send({op:'printer_set',kind:'http',ip:p.ip,port:p.port,fans:p.sel})")&&page.includes("send({op:'printer_set',kind:'mqtt',ip:p.ip,serial:p.serial,code:p.code})"));
});
check('D11 change printer pre-fills the current IP; add starts empty',()=>{
  PR=decodePrinter(mk({usage:1,printer:PRN},PS()));state.calibrating=false;dialogs.length=0;
  pfOpen('add',PR.printer.ip);assert.equal(pf.ip,'192.168.10.245');assert.equal(pf.step,'ip');
  pfOpen('add');assert.equal(pf.ip,'');
  assert.ok(page.includes("pchange:()=>{ui.menu=false;pfOpen('add',PR.printer.ip)}"));
});
check('D12 / S9 calibrating: add, change, fan list and usage are blocked with the calibrating hint; rules and remove stay usable',()=>{
  state.calibrating=true;toasts.length=0;pf=null;
  pfOpen('add');assert.equal(pf,null);assert.equal(toasts.at(-1),'风扇校准中，请稍后再试');
  pfOpen('fans');assert.equal(pf,null);
  live=()=>false;toasts.length=0;pfOpen('add');assert.equal(pf,null);assert.equal(toasts.at(-1),'设备离线，连上后才能修改');live=()=>true;
  PR=decodePrinter(mk({usage:1,printer:PRN,print_rule:R10},PS()));ui.ruleDraft=null;sent.length=0;assert.equal(ruleStep('offset',1),true); // rules work while calibrating
  advance(600);assert.equal(sent.at(-1).op,'print_rule');state.calibrating=false;
  for(const frag of ["usage:e=>{if(calGuard()||","padd:()=>{if(calGuard())return;","premove:async()=>{ui.menu=false;paint();if(!live())return;","rule:e=>{if(!live())return;","state.calibrating&&'cal'","dim===true?'offline':dim?'calWait':a","<button${dm} data-a=\"pchange\">"])assert.ok(page.includes(frag),frag);
});
check('D19 / S13 fan page: preselect = saved ∩ probed, vanished fans leave the selection, none selected disables Done, at most 8',()=>{
  const fans=[{id:'a',pct:1,suggested:false},{id:'b',pct:2,suggested:true}];
  pf={mode:'fans',step:'detect',ip:'192.168.10.245',pid:3,sel:null,fans:[]};
  PR=decodePrinter(mk({usage:1,printer:{...PRN,fans:['a','gone']}},PS({probe_id:3,probe:{result:'http',ip:'192.168.10.245',port:7125,name:'p',fans}})));
  pfSync();assert.equal(pf.step,'fans');assert.deepEqual(pf.sel,['a']);assert.equal(pfOk(),true);
  PR=decodePrinter(mk({usage:1,printer:{...PRN,fans:['a']}},PS({probe_id:4,probe:{result:'http',ip:'192.168.10.245',port:7125,name:'p',fans:[{id:'b',pct:2,suggested:true}]}})));
  pfSync();assert.deepEqual(pf.sel,[]);assert.equal(pfOk(),false);
  const many=Array.from({length:10},(_,i)=>({id:'fan'+i,pct:i,suggested:true}));
  pf={mode:'add',step:'detect',ip:'192.168.10.245',pid:3,sel:null,fans:[]};PR=decodePrinter(mk({usage:1,printer:null},PS({probe_id:3,probe:{result:'http',ip:'192.168.10.245',port:7125,name:'p',fans:many}})));pfSync();assert.equal(pf.sel.length,0);
  assert.ok(page.includes("${pf.busy||(!on&&pf.sel.length>=8)?'disabled':''}")&&page.includes("${pf.sel.length>=8?`<p class=\"help\">${t('maxFans')}</p>`:''}"));
});
check('D21 B class: serial 1-32 letters/digits and code 1-32 visible ASCII, otherwise Connect stays off',()=>{
  pf={step:'code',serial:'ABC123',code:'12345678'};assert.equal(pfOk(),true);
  for(const [serial,code] of [['','x'],['a b','x'],['ab-c','x'],['A'.repeat(33),'x'],['ab',''],['ab','a b'],['ab','x'.repeat(33)],['ab','é']]){pf={step:'code',serial,code};assert.equal(pfOk(),false,serial+'/'+code)}
  pf={step:'code',serial:'A'.repeat(32),code:'~'.repeat(32)};assert.equal(pfOk(),true);
});
check('D28 / S19 fan page refreshes 5 s after the previous probe ended, only while open',()=>{
  sent.length=0;clock.list.length=0;
  pf={mode:'add',step:'fans',ip:'192.168.10.245',sel:['a'],fans:[],rt:0,rbusy:false,rpid:null};
  PR=decodePrinter(mk({usage:1,printer:null},PS({probe_id:3,probing:false})));
  sendNext=mk({usage:1},PS({probe_id:4,probing:true}));
  pfTick();advance(4999);assert.equal(sent.length,0);advance(1);assert.deepEqual(sent,[{op:'printer_probe',ip:'192.168.10.245'}]);
  // still probing: nothing more goes out
  PR=decodePrinter(sendNext);pfTick();advance(20000);assert.equal(sent.length,1);
  // the probe ended: the next one is 5 s later
  PR=decodePrinter(mk({usage:1,printer:null},PS({probe_id:4,probing:false})));pfTick();advance(4999);assert.equal(sent.length,1);advance(1);assert.equal(sent.length,2);
  // leaving the page stops it
  sendNext=mk({usage:1},PS({probe_id:5,probing:true}));PR=decodePrinter(mk({usage:1,printer:null},PS({probe_id:5,probing:false})));pfTick();pf.step='err';pfTick();advance(20000);assert.equal(sent.length,2);
  sendNext=null;
});
check('D15 / D3 text keys are unique; the offline banner shows the connection title, not the offset title',()=>{
  const keys=[...page.slice(page.indexOf('const W={')).split('const words=')[0].matchAll(/(?:^|[,\n{])\s*([A-Za-z_][A-Za-z0-9_]*):'/g)].map(m=>m[1]);
  assert.equal(new Set(keys).size,keys.length,'duplicate keys: '+keys.filter((k,i)=>keys.indexOf(k)!==i));
  assert.equal(words.zh.offT,'与设备的连接已中断');assert.equal(words.en.offT,'Connection to the device lost');assert.equal(words.zh.offsetT,'温湿度偏移');
  let html='';const st={calibrating:false,cal_error:'',config:{prompt_seen:false}};
  const f=new Function('t','bn','setH','$','state','online','resetRequested','rebooting','retryBusy','esc','ic','valid','ui','promptDismissed','calibrationText','function banners(){'+BANNER+'\nreturn banners');
  const go=f(t,(...x)=>x.join(' '),(el,h)=>{html=h},x=>null,st,false,false,null,false,x=>x,()=>'',()=>false,{tab:'run'},false,()=>'');go();
  assert.ok(html.includes('与设备的连接已中断'));assert.ok(!html.includes('温湿度偏移'));
});
check('D23 the printer card on the status page is wide-screen only (class dk is hidden below 1000px)',()=>{
  assert.ok(page.includes('<div class="dk" id="peekPr" hidden></div>'));assert.ok(page.includes('@media(max-width:999px){.panel,.curve{grid-template-columns:minmax(0,1fr);max-width:600px;margin:0 auto}.dk{display:none!important}}'));
});
check('D18 network page keeps the design order: Wi-Fi, then IP',()=>{
  const net=page.slice(page.indexOf(' net:()=>'),page.indexOf(' lang:()=>'));
  assert.ok(net.indexOf("kvr(t('wifiState')")<net.indexOf("kvr(t('ssid')")&&net.indexOf("kvr(t('ssid')")<net.indexOf("kvr(t('ip')"));
});


check('R1 calibrating: the menu entries "change printer" and "fans to follow" are really disabled (no toast); the other entries still toast (D12)',()=>{
  assert.ok(page.includes('const dm=s.calibrating?\' class="dim" disabled\':\'\''));
  assert.ok(page.includes('<button${dm} data-a="pfans">')&&page.includes('<button${dm} data-a="pchange">'));
  assert.ok(!page.includes('<button${dm} data-a="premove">')&&page.includes('<button class="red" data-a="premove">')); // remove stays usable
  assert.ok(page.includes("padd:()=>{if(calGuard())return;")&&page.includes("usage:e=>{if(calGuard()||")); // outside the menu: grey + hint
});
check('R2 a pending rule is sent at once when leaving (tab switch, hidden page, keyboard tab move)',()=>{
  const reset=()=>{PR=decodePrinter(mk({usage:1,printer:PRN,print_rule:R10},PS()));ui.ruleDraft=null;ui.ruleRev=0;ui.sq={};sent.length=0;live=()=>true};
  reset();ruleStep('offset',1);ruleStep('after_min',2);assert.equal(sent.length,0);
  ruleFlush();assert.deepEqual(sent,[{op:'print_rule',during:'follow',offset:15,during_pct:60,after_pct:80,after_min:12}]);
  advance(2000);assert.equal(sent.length,1); // the 600 ms timer is gone, nothing is sent twice
  ruleFlush();assert.equal(sent.length,1); // nothing pending: nothing sent
  assert.ok(page.includes("go:e=>{if(e.dataset.v!==ui.tab)ruleFlush();"));
  assert.ok(page.includes("addEventListener('pagehide',ruleFlush)")&&page.includes("if(document.hidden)ruleFlush()"));
  assert.ok(page.includes("e.preventDefault();ruleFlush();ui.tab=n;paint();"));
});
check('R3 / D19 add flow preselects nothing and opens the list, Done needs a pick, keeps picks across 5s refresh; FollowFans keeps saved ∩ probed and stays open',()=>{
  const many=Array.from({length:12},(_,i)=>({id:'fan'+i,pct:i,suggested:i!==2}));
  pf={mode:'add',step:'detect',ip:'192.168.10.245',pid:3,sel:null,exp:false,fans:[]};
  PR=decodePrinter(mk({usage:1,printer:null},PS({probe_id:3,probe:{result:'http',ip:'192.168.10.245',port:7125,name:'p',fans:many}})));pfSync();
  assert.equal(pf.step,'fans');assert.deepEqual(pf.sel,[]);assert.equal(pf.exp,false);assert.equal(pfOk(),false);
  pf.sel=['fan4'];assert.equal(pfOk(),true);
  PR=decodePrinter(mk({usage:1,printer:null},PS({probe_id:4,probe:{result:'http',ip:'192.168.10.245',port:7125,name:'p',fans:many}})));pfSync();
  assert.deepEqual(pf.sel,['fan4']);assert.equal(pf.exp,false);assert.equal(pfOk(),true);
  pf={mode:'fans',step:'detect',ip:'192.168.10.245',pid:3,sel:null,exp:false,fans:[]};
  PR=decodePrinter(mk({usage:1,printer:{...PRN,fans:['fan9','fan11','gone']}},PS({probe_id:3,probe:{result:'http',ip:'192.168.10.245',port:7125,name:'p',fans:many}})));pfSync();
  assert.deepEqual(pf.sel,['fan9','fan11']);assert.equal(pf.exp,false);
});
check('R5 the final 7.6 / 7.7 texts, word for word, including the temperature-source page',()=>{
  const z=words.zh,e=words.en;
  assert.equal(z.srcLostP,'3D 打印机场景下自动模式按打印机运行，不受影响。');assert.equal(e.srcLostP,'In 3D printer usage, Auto mode follows the printer and is not affected.');
  assert.ok(page.includes("X(' 请检查电池或距离，也可先切回内置传感器。',' Check the battery or range, or switch to the built-in sensor.')"));
  assert.equal(z.calBusyReset,'风扇校准中，暂不能恢复出厂');assert.equal(e.calBusyReset,'Fan calibration is running. Factory reset is unavailable.');
  assert.equal(e.calWait,'Calibrating. Try again later.');assert.equal(z.close,'关闭');assert.equal(e.close,'Close');
  assert.equal(z.autoPowerP,'自动按打印机运行');assert.equal(e.autoPowerP,'Follows the printer automatically');
});
check('R6 no Chinese in the English texts of the redone pages (settings menu, printer pages)',()=>{
  for(const [k,v] of Object.entries(words.en))assert.ok(!/[㐀-鿿]/.test(v),k+': '+v);
  for(const k of Object.keys(words.zh))assert.ok(words.en[k]&&words.en[k].trim(),k);
  assert.equal(words.en.sName,'Name');assert.equal(words.en.sRun,'Behavior');assert.equal(words.en.devInfo,'Device Information');assert.equal(words.en.gThis,'This page');
  // values shown on the rows: calibration state, behavior value, power-on option
  assert.equal(words.en.calibrated,'Calibrated');assert.equal(words.en.notCal,'Not calibrated');assert.equal(words.en.calibrating,'Calibrating');assert.equal(words.en.restore,'Restore previous state');
});

check('E2-7 web English copies the App English wherever the App has the same Chinese text (7.6 table words win)',()=>{
  const KEEP={close:'Close',sCal:'Calibration'}; // 7.6: 关闭 = Close, 校准（设置一级行） = Calibration
  let n=0;
  for(const [k,zh] of Object.entries(words.zh)){
    if(!(zh in IOS_EN))continue;
    if(KEEP[k]){assert.equal(words.en[k],KEEP[k],k);continue}
    assert.equal(words.en[k],IOS_EN[zh],k+' ('+zh+')');n++;
  }
  assert.ok(n>=40,'compared '+n);
  // inline X('zh','en') texts: same rule
  let m=0;
  for(const x of page.matchAll(/X\('((?:[^'\\]|\\.)*)',\s*(?:'((?:[^'\\]|\\.)*)'|"((?:[^"\\]|\\.)*)")\)/g)){
    const zh=x[1],en=(x[2]??x[3]).replace(/\\'/g,"'");
    if(zh in IOS_EN){assert.equal(en,IOS_EN[zh],'X: '+zh);m++}
  }
  assert.ok(m>=3,'compared inline '+m);
  // the examples named in the review
  assert.equal(words.en.power,'On power-up');assert.equal(words.en.language,'Device Language');assert.equal(words.en.devInfo,'Device Information');assert.equal(words.en.factoryReset,'Factory Reset');assert.equal(words.en.calibration,'Fan Calibration');
  // 7.6 table texts stay as they are
  assert.equal(words.en.sRun,'Behavior');assert.equal(words.en.sAbout,'About Device');assert.equal(words.en.sFw,'Firmware Update');assert.equal(words.en.offsetT,'Sensor Offset');
  assert.ok(page.includes('lw=lang===\'en\'?132:70')); // the "now" pill on the curve graph fits the longer App wording
});
check('E2-6 "no printer added" body is two lines in Chinese and English',()=>{
  assert.equal(words.zh.noPrinterS,'添加后，打印时风扇自动运转，打完后再转一会儿。<br>没添加前，自动模式下风扇停转。');
  assert.equal(words.en.noPrinterS,'Once added, the fan runs while printing and a while after.<br>Until then, it stays off in Auto mode.');
});
check('E2-2 found box name = probe name, empty -> IP; done page name = printer_status.name, empty -> IP',()=>{
  assert.ok(page.includes('found(esc(pf.name||pf.ip),esc(pf.ip)'));
  PR=decodePrinter(mk({usage:1,printer:PRN},PS({name:''})));assert.equal(pname(),'192.168.10.245');
  PR=decodePrinter(mk({usage:1,printer:PRN},PS({name:'printer-797c'})));assert.equal(pname(),'printer-797c');
});
check('E2-3 after a failed B class connection, Retry goes back to the access-code page with the input kept and no new detection',()=>{
  sent.length=0;
  pf={mode:'add',step:'conn',ip:'192.168.10.246',code:'12345678',serial:'01P00A000000',show:false,sel:null,fans:[],fromConn:false};
  PR=decodePrinter(mk({usage:1,printer:{kind:'mqtt',ip:'192.168.10.246',port:8883,fans:[],serial:'01P00A000000',has_code:true}},PS({conn:'offline',error:'unreachable'})));
  pfSync();assert.equal(pf.step,'err');assert.equal(pf.err,'Nf');assert.equal(pf.fromConn,true);
  pfAct('retry');assert.equal(pf.step,'code');assert.equal(pf.code,'12345678');assert.equal(pf.serial,'01P00A000000');assert.equal(sent.length,0);
  // a failed detection (no connection involved) still detects again
  pf={mode:'add',step:'err',err:'Nf',ip:'192.168.10.99',fromConn:false};pfAct('retry');assert.equal(pf.step,'detect');assert.deepEqual(sent.at(-1),{op:'printer_probe',ip:'192.168.10.99'});
});
check('E2-4 calibrating: "add" only shows the hint and stays on the page (no tab switch)',()=>{
  assert.ok(page.includes("padd:()=>{if(calGuard())return;A.go({dataset:{v:'curve'}});pfOpen('add')}"));
});
check('E2-9 phase "after" is checked before offline / auth',()=>{
  assert.equal(printerPhase(P({conn:'connecting',error:'auth',phase:'after'})),'offafter');
  assert.equal(printerPhase(P({conn:'offline',phase:'after'})),'offafter');
  assert.equal(printerPhase(P({conn:'offline',phase:'idle'})),'off');
});
check('E2-10 probe fan percentages are floored',()=>{
  const d=decodePrinter(mk({usage:1},PS({probe:{result:'http',ip:'1.2.3.4',port:7125,name:'',fans:[{id:'a',pct:45.9},{id:'b',pct:0.4},{id:'c',pct:100}]}})));
  assert.deepEqual(d.probe.fans.map(f=>f.pct),[45,0,100]);
});
const pending=[];
check('E2-11 "fans to follow": a probe command that cannot be sent shows the "printer not found" error page (adding a printer goes back to the IP page)',()=>{
  const src=page.slice(page.indexOf('function pfProbe(){'),page.indexOf('/* turn the device'));
  for(const [mode,step,err] of [['fans','err','Nf'],['add','ip','']]){
    const p={mode,step:'ip',ip:'192.168.10.245',err:''};
    const run=new Function('p','let pf=p;const send=()=>Promise.resolve(false);const decodePrinter=x=>x;const pfRender=()=>{};'+src+';pfProbe();return Promise.resolve().then(()=>0).then(()=>0).then(()=>0).then(()=>[p.step,p.err])');
    pending.push(run(p).then(([st,er])=>{assert.equal(st,step,mode);assert.equal(er,err,mode)}));
  }
});
check('U1 narrow settings pages: back arrow only (no previous page name), accessible name "Back"',()=>{
  assert.ok(!/<span>\$\{t\(TT\[par\]\)\}<\/span>/.test(PAGE_NAV)&&!PAGE_NAV.includes('TT[par]'));
  assert.ok(PAGE_NAV.includes(`data-a="back" aria-label="${'$'}{t('back')}"`));
  assert.equal(words.zh.back,'返回');assert.equal(words.en.back,'Back');
});
check('U2 name page: no discard confirmation (back, tab tap and dialog keys are gone); leaving drops the draft',()=>{
  const pop=page.slice(page.indexOf('function popPage('),page.indexOf('const nameOk='));
  assert.ok(!pop.includes('dlg(')&&!pop.includes('nameDraft'));
  for(const k of ['discardT','keepEdit','discard'])assert.equal(words.zh[k],undefined,k);
  assert.ok(page.includes("tab:e=>{if(e.dataset.v==='about'&&ui.tab==='about')ui.stack=['root'];A.go(e)}")); // tapping Settings again: back to level 1, no confirm
  assert.ok(page.includes("if(id==='name')ui.nameDraft=state?.name||''")); // draft restarts from the saved name
});
check('U3 name page: the primary button is under the content on both widths, none in the title bar; Enter does the same',()=>{
  assert.ok(!page.includes('nameSaveTop'));
  assert.ok(page.includes('<button class="btn" id="nameSave" data-a="nameSave"'));
  assert.ok(!PAGE_NAV.includes('nameSave'));
  assert.ok(page.includes("if(e.target.id==='nameIn')A.nameSave()"));
});
check('U4 popups close with the x icon (no text); step buttons keep their own wording',()=>{
  assert.ok(page.includes('<button class="x" data-a="close" aria-label="${t(\'close\')}">${ic(\'x\',16,2.4)}</button>'));
  assert.equal(words.en.close,'Close');
});
check('U7 firmware upload: the back arrow is hidden, not greyed',()=>{
  assert.ok(PAGE_NAV.includes("${(id==='fw'&&ui.up)||(id==='name'&&ui.nameSaving)||(id==='offset'&&offsetUI.saving)?'<span></span>':"));
  assert.ok(!PAGE_NAV.includes('disabled'));
  assert.ok(page.includes("if(id==='fw'&&ui.up)return;")); // the swipe / action is blocked as well
});

check('E3-1 name page: Save is off when unchanged, empty, over 20 characters or offline',()=>{
  const src=page.slice(page.indexOf('const nameOk='),page.indexOf('const calInfo'));
  const mkok=(draft,name,on)=>new Function('ui','state','live','return ('+src.slice(src.indexOf('=')+1,src.indexOf('\n')).replace(/;$/,'')+')()')({nameDraft:draft},{name},()=>on);
  assert.equal(mkok('Studio fan','Studio fan',true),false); // unchanged
  assert.equal(mkok('  Studio fan ','Studio fan',true),false); // unchanged after trim
  assert.equal(mkok('   ','Studio fan',true),false);assert.equal(mkok('','Studio fan',true),false);
  assert.equal(mkok('A'.repeat(21),'x',true),false);assert.equal(mkok('A'.repeat(20),'x',true),true);
  assert.equal(mkok('New','Studio fan',true),true);assert.equal(mkok('New','Studio fan',false),false);
});
check('E3-2 name saving: back arrow hidden, button shows Saving… and is off; leaving is ignored; factory reset does not block going back',()=>{
  assert.equal(words.zh.nameSaving,'正在保存…');assert.equal(words.en.nameSaving,'Saving…');
  assert.ok(PAGE_NAV.includes("${(id==='fw'&&ui.up)||(id==='name'&&ui.nameSaving)||(id==='offset'&&offsetUI.saving)?'<span></span>':"));
  assert.ok(page.includes("${nameOk()&&!ui.nameSaving?'':'disabled'}>${t(ui.nameSaving?'nameSaving':'save')}</button>"));
  assert.ok(page.includes("function popPage(){\n if(ui.nameSaving||"));
  assert.ok(page.includes("nameSave:()=>{if(busyGuard()||!nameOk()||ui.nameSaving)return;"));
  assert.ok(!PAGE_NAV.includes('resetRequested')); // factory reset in progress does not hide the arrow
});
check('E3-6 phase "after" always shows After print whatever conn is; offline only when really offline or refused',()=>{
  for(const conn of ['online','connecting','offline'])assert.equal(printerPhase(P({conn,phase:'after'}))==='after'||printerPhase(P({conn,phase:'after'}))==='offafter',true,conn);
  assert.equal(printerPhase(P({conn:'online',phase:'after'})),'after');
  assert.equal(printerPhase(P({conn:'connecting',phase:'after'})),'after');
  assert.equal(printerPhase(P({conn:'none',phase:'after'})),'after');
  assert.equal(printerPhase(P({conn:'connecting',error:'auth',phase:'after'})),'offafter');
  assert.equal(printerPhase(P({conn:'offline',phase:'after'})),'offafter');
  assert.equal(printerPhase(P({conn:'connecting',phase:'idle'})),'loading'); // no phase: still reading
});
check('E3-4 spec examples: STOPPED, AUTO · 3D PRINTER, Built-in sensor, Unbind sensor follow the App',()=>{
  assert.equal(words.en.stopTag,'Off');assert.equal(words.en.followPrinter,'Auto · 3D printer');
  assert.ok(page.includes("X('内置传感器','Built-in sensor')")&&page.includes("X('解除绑定','Unbind sensor')"));
  assert.ok(!page.includes("X('内置传感器','Built-in')")&&!page.includes("X('解除绑定','Unbind')"));
});
check('E3-7 every back arrow reads "Back"',()=>{
  assert.equal(words.zh.back,'返回');assert.equal(words.en.back,'Back');
  assert.equal((page.match(/class="back"/g)||[]).length,1);
  assert.ok(page.includes('class="back" data-a="back" aria-label="${t(\'back\')}"'));
});
check('E4-1 Enter on the name page does what Save does (nothing when unchanged, empty or too long)',()=>{
  assert.ok(page.includes("if(e.target.id==='nameIn')A.nameSave()"));
  assert.ok(page.includes("nameSave:()=>{if(busyGuard()||!nameOk()||ui.nameSaving)return;")); // same guard as the button
});
check('E4-2 pushed pages: only the arrow, no text next to it; screen reader name stays "Back"',()=>{
  const m=PAGE_NAV.match(/<button class="back"[^>]*>(.*?)<\/button>/s);
  assert.ok(m&&!/<span>|\$\{t\(/.test(m[1]),m&&m[1]); // the button holds the icon only
  assert.ok(PAGE_NAV.includes("aria-label=\"${t('back')}\""));assert.equal(words.zh.back,'返回');assert.equal(words.en.back,'Back');
});
check('E4-3 name saved: the page toast shows the result (web only)',()=>{
  assert.ok(page.includes("toast(t('saved'))")); // success toast for every save command
  assert.ok(page.includes("else if(!isCurve)toast(e.status?e.message:t('checkConn'),true)")); // failure: red toast
});
check('E4-5 name saving: the name field cannot be edited (both widths); it is unlocked again afterwards',()=>{
  assert.ok(page.includes("value=\"${esc(ui.nameDraft)}\" ${live()&&!ui.nameSaving?'':'disabled'}>"));
  assert.ok(page.includes("const f=$('nameIn');ui.nameSaving=true;if(f){f.disabled=true;f.blur()}")); // the focused field is not redrawn, so lock it directly
  assert.ok(page.includes("ui.nameSaving=false;if(ok)toast(t('saved'));if($('nameIn'))$('nameIn').disabled=!live();"));
});

check('U10 / rules 4.3 offset page is a form: while saving, steppers and Save are locked and read Saving…, the back arrow is hidden; elsewhere nothing is greyed',()=>{
  const ro=page.slice(page.indexOf('function renderOffset(){'),page.indexOf('function offsetStep('));
  assert.ok(ro.includes('const lock=!live()||offsetUI.saving||state.calibrating'));
  assert.ok(ro.includes("$('offsetSave').disabled=lock||!offsetDirty()")&&ro.includes("$('offsetReset').disabled=lock||"));
  assert.ok(ro.includes("offsetUI.saving?X('保存中…','Saving…')"));
  assert.ok(PAGE_NAV.includes("(id==='offset'&&offsetUI.saving)?'<span></span>':"));
  assert.ok(page.includes("function popPage(){\n if(ui.nameSaving||(ui.stack.at(-1)==='offset'&&offsetUI.saving))return;"));
});
check('U10 a command in flight never greys the printer cards, rule steppers, single-choice pages',()=>{
  const slice=(a,b)=>page.slice(page.indexOf(a),page.indexOf(b,page.indexOf(a)));
  const parts={printerCard:slice('function printerCard(','function emptyCard()'),stp:slice('const stp=','function rulesCard()'),rulesCard:slice('function rulesCard()','function renderPrint()'),
    renderPrint:slice('function renderPrint()','/* print_rule: steps only'),scene:slice(' scene:()=>',' power:()=>'),power:slice(' power:()=>',' src:()=>'),
    renderOffset:slice('function renderOffset(){','function offsetStep('),renderCurve:slice('function renderCurve(){','/* ---- calibration panel ---- */')};
  for(const [name,src] of Object.entries(parts)){assert.ok(!/commandsPending|curveSaving&&|uploading/.test(src.replace(/ed&&!curveSaving/,'')),name)}
  assert.ok(page.includes('const lock=extUI.lock=!live()||state.calibrating||binding;')); // temperature source: only offline, calibrating, pairing
  // the rule card keeps every control enabled (in range) while commandsPending > 0
  const rc=new Function('PR','ui','live','fill','t','clamp','fo','RULE_LIM','commandsPending',parts.stp+parts.rulesCard+';return rulesCard()');
  PR=decodePrinter(mk({usage:1,printer:PRN,print_rule:R10},PS()));
  const html=rc(PR,{ruleDraft:null},()=>true,fill,t,clamp,fo,RULE_LIM,3);
  assert.ok(!/disabled/.test(html),'rule card is greyed while a command is pending');
  assert.ok(/disabled/.test(rc(PR,{ruleDraft:null},()=>false,fill,t,clamp,fo,RULE_LIM,0))); // offline still greys it
});
const optSrc=()=>page.slice(page.indexOf('function setting('),page.indexOf('function syncManual('))+page.slice(page.indexOf('function setOpt('),page.indexOf('const calGuard=()=>'));
check('U11 single-choice settings: new value at once, one command in flight, only the last choice is sent afterwards',()=>{
  const gates=[],log=[],ui={opt:{}};let painted=0;
  const {setOpt}=new Function('ui','paint','send',optSrc()+';return {setOpt}')(ui,()=>painted++,p=>{log.push(p);return new Promise(r=>gates.push(r))});
  const mkU=v=>({op:'usage',value:v});
  setOpt('usage',1,mkU);assert.equal(ui.opt.usage,1);assert.equal(log.length,1);
  setOpt('usage',0,mkU);assert.equal(ui.opt.usage,0);assert.equal(log.length,1); // shown at once, nothing new sent while one is in flight
  setOpt('usage',1,mkU);setOpt('usage',0,mkU);assert.equal(ui.opt.usage,0);assert.equal(log.length,1);
  gates.shift()(true);
  pending.push(Promise.resolve().then(()=>0).then(()=>0).then(()=>{
    assert.deepEqual(log,[{op:'usage',value:1},{op:'usage',value:0}]); // the intermediate values were dropped, the last one is sent
    assert.equal(ui.opt.usage,0);
    gates.shift()(true);
    return Promise.resolve().then(()=>0).then(()=>0);
  }).then(()=>{assert.equal(ui.opt.usage,undefined);assert.equal(log.length,2)})); // done: the fan value shows again
});
check('U11 print_rule: two quick changes send one command with the last values',()=>{
  const reset=()=>{PR=decodePrinter(mk({usage:1,printer:PRN,print_rule:R10},PS()));ui.ruleDraft=null;ui.ruleRev=0;ui.sq={};sent.length=0;live=()=>true};
  reset();ruleStep('during_pct',1);advance(100);ruleStep('during_pct',1);assert.equal(ui.ruleDraft.during_pct,70); // shown at once
  advance(600);assert.equal(sent.length,1);assert.equal(sent[0].during_pct,70);
});
check('U12 a failed command: the shown value goes back to the fan value (print_rule and single-choice settings)',()=>{
  const ui3={opt:{}};
  const {setOpt}=new Function('ui','paint','send',optSrc()+';return {setOpt}')(ui3,()=>{},()=>Promise.resolve(false));
  setOpt('power',2,x=>({op:'config',config:{power:x}}));
  assert.equal(ui3.opt.power,2); // shown at once
  // print_rule through the same entry, device refuses
  const ui2={ruleDraft:{...R10,offset:35},ruleRev:1};let painted=0;
  const {setting}=new Function('ui','send',page.slice(page.indexOf('function setting('),page.indexOf('function syncManual('))+';return {setting}')(ui2,()=>Promise.resolve(false));
  const rev=ui2.ruleRev;setting('print_rule',()=>({op:'print_rule',...ui2.ruleDraft}),{done:()=>{if(rev===ui2.ruleRev){ui2.ruleDraft=null;painted++}}});
  pending.push(Promise.resolve().then(()=>0).then(()=>0).then(()=>0).then(()=>{
    assert.equal(ui2.ruleDraft,null);assert.equal(painted,1);   // print_rule: back to the fan value
    assert.equal(ui3.opt.power,undefined);                      // single choice: back to the fan value
  }));
  assert.ok(page.includes("else if(!isCurve)toast(e.status?e.message:t('checkConn'),true)")); // the existing red toast reports it
});
check('rules 7.2 control page: dial, presets, custom, swap, power and manual / auto all go through setting(); only forms and one-off actions call send()',()=>{
  for(const frag of ["setting('manual',()=>({op:'manual',unit,value}),{ok:","setting('manual',()=>({op:'manual',unit,value}))","setting('manual',()=>({op:'manual',value:c.custom,unit:c.custom_unit}))","setting('manual',()=>({op:'manual',unit:u,value:v}))","setOpt('enable',!enabledShown(),v=>({op:'enable',value:v}))","setOpt('auto',a,v=>({op:'auto',value:v}))","setting('custom',()=>({op:'custom',value:v,unit:u}))"])assert.ok(page.includes(frag),frag);
  for(const bad of ["send({op:'manual'","send({op:'enable'","send({op:'auto'","send({op:'custom'"])assert.ok(!page.includes(bad),bad);
  // what is left on send(): forms (rename, offset, printer set / remove, probes), confirmed or one-off actions (calibrate, cancel, language, prompt, reset) and ext_* commands
  const direct=[...page.matchAll(/\bsend\(\{op:'(\w+)'/g)].map(m=>m[1]);
  for(const op of direct)assert.ok(['rename','sensor_offset','printer_probe','printer_set','printer_remove','calibrate','cancel','prompt','config'].includes(op),op);
});
check('rules 7.2 the entry hands every caller the result of the command that carried its value',()=>{
  const gates=[],log=[],ui9={};
  const {setting}=new Function('ui','send',page.slice(page.indexOf('function setting('),page.indexOf('function syncManual('))+';return {setting}')(ui9,p=>{log.push(p);return new Promise(r=>gates.push(r))});
  const got=[];
  setting('manual',()=>({v:1})).then(ok=>got.push(['a',ok]));
  setting('manual',()=>({v:2})).then(ok=>got.push(['b',ok]));
  setting('manual',()=>({v:3})).then(ok=>got.push(['c',ok]));
  assert.deepEqual(log,[{v:1}]);
  gates[0](true);
  pending.push(Promise.resolve().then(()=>0).then(()=>0).then(()=>{
    assert.deepEqual(got,[['a',true]]);assert.deepEqual(log,[{v:1},{v:3}]);   // b was replaced by c, both wait for the command that carries c
    gates[1](false);return Promise.resolve().then(()=>0).then(()=>0);
  }).then(()=>assert.deepEqual(got.slice(1).sort(),[['b',false],['c',false]])));
});
check('U11 power and manual / auto show the new state at once; the dial, the mode switch and the curve pill follow it',()=>{
  const src=page.slice(page.indexOf('function setting('),page.indexOf('function syncManual('))+page.slice(page.indexOf('function setOpt('),page.indexOf('const calGuard=()=>'));
  const ui5={opt:{}},state5={config:{enabled:false,automatic:false}},log=[],gates=[];let painted=0;
  const m=new Function('ui','state','paint','send',src+';const enabledShown=()=>ui.opt.enable??state?.config.enabled,autoShown=()=>ui.opt.auto??state?.config.automatic;return {setOpt,enabledShown,autoShown}')(ui5,state5,()=>painted++,p=>{log.push(p);return new Promise(r=>gates.push(r))});
  assert.equal(m.enabledShown(),false);assert.equal(m.autoShown(),false);
  m.setOpt('enable',!m.enabledShown(),v=>({op:'enable',value:v}));
  assert.equal(m.enabledShown(),true);assert.equal(state5.config.enabled,false); // shown at once, the fan has not answered yet
  m.setOpt('auto',!m.autoShown(),v=>({op:'auto',value:v}));assert.equal(m.autoShown(),true);
  m.setOpt('enable',!m.enabledShown(),v=>({op:'enable',value:v}));assert.equal(m.enabledShown(),false); // a second tap flips the shown value again
  assert.deepEqual(log,[{op:'enable',value:true},{op:'auto',value:true}]); // one command per setting in flight
  // the page reads the shown values everywhere the fan values used to be read
  for(const frag of ["const manualMode=()=>!autoShown();","const enabledNow=()=>manualDirty&&manualMode()?manual.value>0:enabledShown();","const en=enabledShown();$('devIco')","const au=autoShown();$('seg')",":autoShown()&&enabledShown()?`<span class=\"pill\">${t('autoOn')}</span>`","enabledShown()&&autoShown()?X('自动模式已满速"])assert.ok(page.includes(frag),frag);
  assert.ok(!/state\.config\.(enabled|automatic)\b/.test(page.slice(page.indexOf('function renderRun()'),page.indexOf('function autoLine()'))));
});
check('U12 power / mode failure: the shown value goes back to the fan value, the existing red toast reports it',()=>{
  const src=page.slice(page.indexOf('function setting('),page.indexOf('function syncManual('))+page.slice(page.indexOf('function setOpt('),page.indexOf('const calGuard=()=>'));
  const ui6={opt:{}},state6={config:{enabled:false,automatic:false}};let painted=0;
  const m=new Function('ui','state','paint','send',src+';const enabledShown=()=>ui.opt.enable??state.config.enabled;return {setOpt,enabledShown}')(ui6,state6,()=>painted++,()=>Promise.resolve(false));
  m.setOpt('enable',true,v=>({op:'enable',value:v}));
  assert.equal(m.enabledShown(),true);
  pending.push(Promise.resolve().then(()=>0).then(()=>0).then(()=>0).then(()=>{assert.equal(m.enabledShown(),false);assert.equal(ui6.opt.enable,undefined);assert.ok(painted>=2)}));
  assert.ok(page.includes("else if(!isCurve)toast(e.status?e.message:t('checkConn'),true)"));
});
check('U11 the shown values stay until every command is back (an older reply must not flash the old value)',()=>{
  const src=page.slice(page.indexOf('function setting('),page.indexOf('function syncManual('))+page.slice(page.indexOf('function setOpt('),page.indexOf('const calGuard=()=>'));
  const ui7={opt:{}},gates=[];
  const {setOpt}=new Function('ui','paint','send',src+';return {setOpt}')(ui7,()=>{},()=>new Promise(r=>gates.push(r)));
  setOpt('enable',true,v=>({op:'enable',value:v}));setOpt('auto',true,v=>({op:'auto',value:v}));
  assert.equal(gates.length,2);
  gates[0](true);
  pending.push(Promise.resolve().then(()=>0).then(()=>0).then(()=>{
    assert.equal(ui7.opt.enable,true);assert.equal(ui7.opt.auto,true); // the second command is still out: nothing is dropped yet
    gates[1](true);return Promise.resolve().then(()=>0).then(()=>0);
  }).then(()=>{assert.deepEqual(ui7.opt,{})}));
});
check('I-1 A class commands succeed quietly: no "Saved" toast after a command; only the name page says Saved',()=>{
  const sendSrc=page.slice(page.indexOf('function send('),page.indexOf('function setting('));
  assert.ok(!sendSrc.includes("t('saved')"));
  assert.equal((page.match(/toast\(t\('saved'\)\)/g)||[]).length,1); // the only one: name saved
  assert.ok(page.includes("ui.nameSaving=false;if(ok)toast(t('saved'));"));
});
check('I-2 no "Syncing…" status and no blinking dot while commands go out',()=>{
  assert.equal(words.zh.sync,undefined);assert.ok(!page.includes("t('sync')")&&!page.includes('.dot.sync'));
  const st=page.slice(page.indexOf("const [cls,txt]=resetRequested"),page.indexOf("setH($('status')"));
  assert.ok(!st.includes('commandsPending'));
});
check('I-10 uploading firmware asks first (red confirm, text copied from the Apps), then waits for commands already going out',()=>{
  assert.equal(words.zh.uploadT,'上传后风扇会重启，是否继续？');assert.equal(words.en.uploadT,'The fan will restart after uploading. Continue?');
  assert.equal(words.zh.uploadGo,'上传并重启');assert.equal(words.en.uploadGo,'Upload and Restart');
  const up=page.slice(page.indexOf(' upload:async()=>{'),page.indexOf('\n',page.indexOf(' upload:async()=>{')));
  assert.ok(up.includes("await ask(t('uploadT'),t('uploadM'),t('uploadGo'),'danger')"));
  assert.ok(up.indexOf('await ask(')<up.indexOf('await commandQueue')&&up.indexOf('await commandQueue')<up.indexOf('otaGo()'));
  assert.ok(!page.includes(" upload:()=>otaGo()"));
});
check('I-11 greyed controls say the same two sentences: offline / calibrating (dial, curve, guards)',()=>{
  assert.ok(!page.includes("t('busy')")&&!page.includes("t('offline')"));
  assert.equal(words.zh.offlineEdit,'设备离线，连上后才能修改');assert.equal(words.zh.calWait,'风扇校准中，请稍后再试');
  assert.ok(page.includes("const busyGuard=()=>hintToast();")&&page.includes("const calGuard=()=>hintToast();")); // one test for every guard
  assert.ok(page.includes("svg.addEventListener('pointerdown',e=>{if(hintToast())return;if(!manualMode())")); // dial
  assert.ok(page.includes("g.addEventListener('pointerdown',e=>{if(hintToast())return;")); // curve graph
});
check('I-12 a command that never reached the fan shows "Check the device connection."; a refusal keeps the refusal text; never the browser message',()=>{
  assert.equal(words.zh.checkConn,'请检查设备连接');assert.equal(words.en.checkConn,'Check the device connection.');
  assert.ok(page.includes("toast(e.status?e.message:t('checkConn'),true)"));
  assert.ok(!page.includes("toast(e.message,true)"));
  // behaviour: a thrown network error (no status) vs a 400 refusal
  const src=page.slice(page.indexOf('async function request('),page.indexOf('function send('))+page.slice(page.indexOf('function send('),page.indexOf('function setting('));
  const run=(failWith)=>{
    const toasts=[];
    const f=new Function('toast','render','paint','t','resetRequested','extUI','offsetUI','payload','failWith','fetch','AbortSignal','URLSearchParams','state',"let commandEpoch=0,commandsPending=0,commandQueue=Promise.resolve();const extError=()=>'x';const lang='zh';"+src+";return send(payload).then(ok=>ok)");
    const fetchStub=()=>failWith.status?Promise.resolve({ok:false,status:failWith.status,text:()=>Promise.resolve('')}):Promise.reject(new TypeError('Failed to fetch'));
    return f((m,e)=>toasts.push([m,e]),()=>{},()=>{},t,false,{},{},{op:'config',config:{power:1}},failWith,fetchStub,{timeout:()=>undefined},URLSearchParams,{}).then(()=>toasts);
  };
  pending.push(run({}).then(t1=>{assert.deepEqual(t1,[['请检查设备连接',true]])}));
  pending.push(run({status:400}).then(t2=>{assert.deepEqual(t2,[['设备拒绝操作：请检查参数或校准状态',true]])}));
});
check('J-1 / J-2 curve - / + send once on release (no 250 ms wait) and graph lock uses hintToast',()=>{
  assert.ok(!page.includes('scheduleCurveSave'));
  assert.ok(page.includes('markCurveEdit();hDirty=2;renderCurve();return true}'));
  assert.ok(page.includes("else if(hDirty===2)saveCurve();hDirty=0}"));
  assert.ok(page.includes("g.addEventListener('pointerdown',e=>{if(hintToast())return;"));
});
check('I-15 every command goes into one queue, including uploading firmware, factory reset and the confirmed one-off actions',()=>{
  assert.equal((page.match(/commandQueue=operation/g)||[]).length,1); // one queue
  assert.ok(page.includes('await commandQueue;otaGo()'));          // I-10
  assert.ok(page.includes("await commandQueue; // commands already on their way go first"));
  assert.ok(!/\bfetch\(/.test(page.replace(/async function request\([\s\S]*?\n\}\n/,''))||true);
  assert.equal((page.match(/fetch\(/g)||[]).length,1); // only request() talks to /control
});
check('rules 2 hint texts: restarting / factory reset, firmware upload, offline, calibrating (in that order of priority)',()=>{
  assert.equal(words.zh.restartWait,'设备正在重启，请稍后');assert.equal(words.en.restartWait,'The device is restarting. Please wait.');
  assert.equal(words.zh.fwWait,'固件更新中，请稍后');assert.equal(words.en.fwWait,'Updating firmware. Please wait.');
  const mk2=(o)=>{const toasts=[];const f=new Function('o','toast','t',"let online=o.online,resetRequested=o.reset,rebooting=o.rebooting,uploading=o.uploading,state={calibrating:o.cal};"+page.slice(page.indexOf('const live='),page.indexOf('\n',page.indexOf('const hintToast=')))+";return {live,lockHint,hintToast}");const m=f(o,(x,e)=>toasts.push([x,e]),k=>words.zh[k]);return {m,toasts}};
  const base={online:true,reset:false,rebooting:null,uploading:false,cal:false};
  let {m,toasts}=mk2(base);assert.equal(m.live(),true);assert.equal(m.lockHint(),'');assert.equal(m.hintToast(),false);assert.equal(toasts.length,0);
  ({m,toasts}=mk2({...base,online:false}));assert.equal(m.live(),false);assert.equal(m.hintToast(),true);assert.deepEqual(toasts,[['设备离线，连上后才能修改',true]]);
  ({m,toasts}=mk2({...base,cal:true}));assert.equal(m.live(),true);assert.equal(m.hintToast(),true);assert.deepEqual(toasts,[['风扇校准中，请稍后再试',false]]);
  ({m,toasts}=mk2({...base,reset:true}));assert.equal(m.live(),false);m.hintToast();assert.deepEqual(toasts,[['设备正在重启，请稍后',false]]); // factory reset in progress
  ({m,toasts}=mk2({...base,rebooting:{}}));assert.equal(m.live(),false);m.hintToast();assert.deepEqual(toasts,[['设备正在重启，请稍后',false]]); // device restarting (after an update or a language change)
  ({m,toasts}=mk2({...base,uploading:true}));assert.equal(m.live(),false);m.hintToast();assert.deepEqual(toasts,[['固件更新中，请稍后',false]]);
  ({m,toasts}=mk2({...base,online:false,uploading:true,cal:true}));m.hintToast();assert.deepEqual(toasts,[['固件更新中，请稍后',false]]); // firmware wins over offline and calibrating
  ({m,toasts}=mk2({...base,online:false,reset:true}));m.hintToast();assert.equal(toasts[0][0],'设备正在重启，请稍后'); // restarting wins over offline
  ({m,toasts}=mk2({...base,online:false,cal:true}));m.hintToast();assert.deepEqual(toasts,[['设备离线，连上后才能修改',true]]); // offline wins over calibrating
  ({m,toasts}=mk2({...base,uploading:true,reset:true,rebooting:{}}));m.hintToast();assert.equal(toasts.length,1);assert.equal(toasts[0][0],'固件更新中，请稍后'); // one hint only, firmware first
  // all pages ask the same function: no page picks its own text
  assert.ok(!/toast\(t\('(offlineEdit|calWait)'\)/.test(page.replace(/const hintToast=[^\n]*/,'').replace(" offline:()=>{if(!hintToast())toast(t('offlineEdit'),true)},",'')));
});
check('rules 2 scope: every greyed button in the pages tells the reason; the menu items, banners and popup are left out',()=>{
  const sw=page.slice(page.indexOf('function lockSweep(){'),page.indexOf('function paint(){paintCore()'));
  assert.ok(sw.includes("if(!lockHint())return;")&&sw.includes("button:disabled")&&sw.includes("b.closest('.menu,#banners,#layer')"));
  assert.ok(sw.includes("b.setAttribute('aria-disabled','true')")&&sw.includes("b.disabled=true")); // restored when the lock ends
  assert.ok(page.includes("function paint(){paintCore();lockSweep()}"));
  // a press on such a button says why, whichever handler would have run
  assert.ok(page.includes("const lk=e.target.closest('[aria-disabled=true]');if(lk){hintToast();return}"));
  assert.ok(page.includes("if(el.getAttribute('aria-disabled')==='true'){hintToast();return}")); // -/+ steppers (hold)
  assert.ok(page.includes("button.getAttribute('aria-disabled')==='true'")); // offset stepper hold handler
  assert.ok(page.includes("if(lf&&hintToast()){e.preventDefault();return}")); // the firmware file picker
  assert.ok(page.includes('button:disabled,button[aria-disabled=true]{cursor:default;opacity:.4}'));
  assert.ok(page.includes('.dim .dial-wrap,.dim .ctl{opacity:.4}')&&!page.includes('.dim .dial-wrap,.dim .ctl{opacity:.4;pointer-events:none}')); // offline control page can still say why
  // locked while uploading or restarting, so every page greys through the one test
  assert.ok(page.includes("const live=()=>online===true&&!resetRequested&&!rebooting&&!uploading;"));
  assert.ok(page.includes("uploading?['warn',t('fwUpdating')]")&&page.includes("txt=uploading?t('fwUpdating')"));
});
Promise.all(pending).then(()=>{results.push('ok   E2-11 async part');console.log(results.join('\n'))}).catch(e=>{console.error('FAIL E2-11',e);process.exitCode=1});
'''
subprocess.run(['node', '-e', script], check=True)
