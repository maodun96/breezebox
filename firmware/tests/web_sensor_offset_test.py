"""Exercise sensor-offset steps and hold timing without a controller."""
from pathlib import Path
import subprocess

page = (Path(__file__).parents[1] / 'web/index.html').read_text()
code = page.split('const offsetUI=', 1)[1].split('const extUI=', 1)[0]
script = r'''
const assert=require('node:assert/strict');
let now=0,sequence=0,timers=new Map(),listeners={};
const setTimeout=(fn,ms)=>{let id=++sequence;timers.set(id,{fn,at:now+ms,period:0});return id};
const setInterval=(fn,ms)=>{let id=++sequence;timers.set(id,{fn,at:now+ms,period:ms});return id};
const clearTimeout=id=>timers.delete(id),clearInterval=clearTimeout;
function advance(ms){const end=now+ms;while(true){let next=[...timers.entries()].filter(([,v])=>v.at<=end).sort((a,b)=>a[1].at-b[1].at)[0];if(!next)break;let [id,v]=next;now=v.at;if(v.period)v.at+=v.period;else timers.delete(id);v.fn()}now=end}
const document={addEventListener:(name,fn)=>listeners[name]=fn},addEventListener=(name,fn)=>listeners['window_'+name]=fn;
let state={config:{temp_offset:0,humidity_offset:0},calibrating:false},online=true;const $=()=>({}),narrow=()=>false;
const live=()=>online,clamp=(n,a,b)=>Math.max(a,Math.min(b,n)),X=(a,b)=>a;
''' + 'const offsetUI=' + code + r'''
renderOffset=()=>{};
const button={disabled:false,getAttribute:()=>null,dataset:{key:'temp',dir:'1'},contains:x=>x===button,getBoundingClientRect:()=>({left:10,right:50,top:20,bottom:60})};
const down=()=>listeners.pointerdown({button:0,pointerId:1,target:{closest:()=>button}});
const up=()=>listeners.window_pointerup({pointerId:1});
const move=(id,x,y)=>listeners.pointermove({pointerId:id,clientX:x,clientY:y});
down();advance(399);assert.equal(offsetUI.temp,0);up();offsetStep('temp',1);assert.equal(offsetUI.temp,1);
down();advance(400);assert.equal(offsetUI.temp,2);advance(300);assert.equal(offsetUI.temp,5);up();assert.equal(offsetHold.suppress,true);advance(300);assert.equal(offsetUI.temp,5);assert.equal(offsetHold.suppress,false);
down();advance(400);listeners.pointerout({pointerId:1,relatedTarget:null});let n=offsetUI.temp;advance(300);assert.equal(offsetUI.temp,n);up();advance(0);
down();advance(400);listeners.window_pointercancel({pointerId:1});n=offsetUI.temp;advance(300);assert.equal(offsetUI.temp,n);
down();advance(200);move(2,51,40);advance(200);assert.equal(offsetUI.temp,n+1);move(1,51,40);assert.equal(offsetHold.suppress,true);n=offsetUI.temp;up();assert.equal(offsetHold.suppress,true);advance(300);assert.equal(offsetUI.temp,n);
down();move(1,51,40);assert.equal(offsetHold.suppress,true);up();assert.equal(offsetHold.suppress,true);advance(500);assert.equal(offsetUI.temp,n);
// Touch keeps pointer capture on the button, so only pointermove shows the finger left it: moves inside keep repeating, crossing any edge stops the repeat, release adds no step.
for(const [x,y] of [[9,40],[51,40],[30,19],[30,61]]){
 down();advance(400);move(1,30,40);move(1,10,20);move(1,50,60);n=offsetUI.temp;advance(100);assert.equal(offsetUI.temp,n+1);
 move(1,x,y);advance(500);assert.equal(offsetUI.temp,n+1);up();advance(0);assert.equal(offsetUI.temp,n+1);assert.equal(offsetHold.suppress,false);
}
offsetUI.temp=99;down();advance(400);assert.equal(offsetUI.temp,100);advance(500);assert.equal(offsetUI.temp,100);up();advance(0);
offsetUI.temp=0;online=false;assert.equal(offsetStep('temp',1),false);online=true;state.calibrating=true;assert.equal(offsetStep('temp',1),false);state.calibrating=false;offsetUI.saving=true;assert.equal(offsetStep('temp',1),false); // B class form: steppers are locked while the save is in flight

assert.equal(offsetFormat(0,true),'0.0°C');assert.equal(offsetFormat(15,true),'+1.5°C');assert.equal(offsetFormat(-8,false),'-8%');
assert.equal(offsetSupported({config:{temp_offset:'0',humidity_offset:0}}),false);assert.equal(offsetSupported({config:{temp_offset:0,humidity_offset:0}}),true);
console.log('Sensor offset click, hold timing, stop conditions, limits and capability checks passed');
'''
subprocess.run(['node', '-e', script], check=True)
