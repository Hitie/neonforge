// Execute the actual emitted controller in a minimal DOM, without a browser or network.
const assert = require('node:assert/strict');
const {execFileSync} = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const binary = path.resolve(process.argv[2], 'nf_console.exe');
const project = path.resolve(__dirname, '../examples/console/original-workbench.json');
const html = execFileSync(binary, ['preview', project], {encoding:'utf8'});
const embedded = html.match(/<script id="project" type="application\/json">([\s\S]*?)<\/script>/)[1];
const script = html.match(/<script>\s*([\s\S]*?)<\/script>/)[1];
class Element {
    constructor(tag='DIV') {
        this.tagName=tag.toUpperCase();this.children=[];this.attrs={};this.listeners={};this.dataset={};
        this.value='';this.textContent='';this.classes=new Set();
        this.classList={toggle:(name,force)=>{if(force)this.classes.add(name);else this.classes.delete(name)}};
    }
    append(...children){this.children.push(...children)}
    replaceChildren(...children){this.children=[...children]}
    setAttribute(name,value){this.attrs[name]=value}
    addEventListener(name,fn){this.listeners[name]=fn}
}
const ids={};
for(const match of html.matchAll(/<(\w+)[^>]*\bid="([^"]+)"[^>]*>/g))ids[match[2]]=new Element(match[1]);
ids.project.textContent=embedded;
ids.workspace.classes.add('hidden');
const nav=['settings','bindings','console'].map(tab=>{const e=new Element('button');e.dataset.tab=tab;return e});
const listeners={};
const context=vm.createContext({document:{getElementById:id=>ids[id],createElement:tag=>new Element(tag),querySelectorAll:()=>nav},window:{addEventListener:(name,fn)=>listeners[name]=fn},TextEncoder,Blob,URL,setTimeout:()=>0,console});
vm.runInContext(script,context);
const get=expr=>vm.runInContext(expr,context);
function key(code,extra={}){listeners.keydown({code,repeat:false,ctrlKey:false,altKey:false,shiftKey:false,metaKey:false,target:new Element(),preventDefault(){},...extra})}
const up=code=>listeners.keyup({code});
const buttons=(parent,text)=>parent.children.flatMap(e=>[...(e.tagName==='BUTTON'&&e.textContent===text?[e]:[]),...buttons(e,text)]);
const queue=()=>JSON.parse(get('JSON.stringify(pending)'));
assert.equal(get('menu'),false);
key('Backslash');assert.equal(get('menu'),true);
key('Backslash');assert.equal(get('menu'),true);
up('Backslash');key('Backslash',{repeat:true});assert.equal(get('menu'),true);
listeners.blur();key('Backslash');assert.equal(get('menu'),false);
up('Backslash');key('Backslash',{target:new Element('input')});assert.equal(get('menu'),false);
up('Backslash');ids.open.onclick();assert.equal(get('menu'),true);
buttons(ids['binding-rows'],'Rebind')[0].onclick();
key('F10');up('F10');assert.equal(get("bindings.get('core.menu')"),'F10');
key('Backslash');assert.equal(get('menu'),true);up('Backslash');
key('F10');assert.equal(get('menu'),false);up('F10');
ids.open.onclick();
const settingInput=ids['setting-rows'].children[0].children[1].children[0];
settingInput.checked=false;settingInput.listeners.change();
assert.equal(get("values.get('core.diagnostics')"),false);
const native = execFileSync(binary,['run',project],{input:queue().map(c=>JSON.stringify(c)).join('\n')+'\n{"op":"snapshot"}\n',encoding:'utf8'}).trim().split('\n').map(JSON.parse);
assert.ok(native.every(r=>r.ok));
assert.equal(native.at(-1).result.bindings['core.menu'],'F10');
assert.equal(native.at(-1).result.values['core.diagnostics'],false);
ids.clear.onclick();
assert.equal(queue().length,0);
assert.equal(get("bindings.get('core.menu')"),'Backslash');
assert.equal(get("values.get('core.diagnostics')"),true);
for(let i=0;i<64;++i){ids.command.value='{"op":"snapshot"}';ids.queue.onclick()}
ids.queue.onclick();assert.equal(queue().length,64);assert.equal(ids.status.className,'error');
assert.equal(fs.readFileSync(project,'utf8').includes('"binding": "Backslash"'),true);
console.log('PASS emitted preview controller: input edges, rebind, native replay, reset and bounded queue');
