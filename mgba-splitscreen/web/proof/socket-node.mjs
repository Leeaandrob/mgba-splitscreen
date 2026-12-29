import { readFile } from 'node:fs/promises';
import { createRequire } from 'node:module';
import { dirname } from 'node:path';
import { fileURLToPath } from 'node:url';
const gluePath=fileURLToPath(new URL('../mgba-splitscreen-web.js',import.meta.url));
const code=await readFile(gluePath,'utf8');
const fake={exports:{}};
const factory=new Function('module','exports','require','__dirname','__filename',code+'\nreturn module.exports;')(
  fake,fake.exports,createRequire(import.meta.url),dirname(gluePath),gluePath);
let next=1, error='', listener=0;
const sockets=new Map();
const fail=s=>{error=s;return -1};
const host={
  bind(_addr,port) { if(listener) {fail('address in use');return 0} const h=next++;sockets.set(h,{kind:1,port,queue:[]});listener=h;return h },
  tcp() {const h=next++;sockets.set(h,{kind:0,buf:[],peer:0,closed:false});return h},
  listen(h) {const s=sockets.get(h);if(!s||s.kind!==1)return fail('invalid state');s.listening=true;return 0},
  accept(h) {const s=sockets.get(h);if(!s?.queue.length){fail('would block');return 0}return s.queue.shift()},
  connect(h,_addr,port) {const s=sockets.get(h),l=sockets.get(listener);if(!s||!l||!l.listening||l.port!==port)return fail('refused');const p=host.tcp();s.peer=p;sockets.get(p).peer=h;l.queue.push(p);return 0},
  send(h,b) {const s=sockets.get(h),p=sockets.get(s?.peer);if(!s||!p||s.closed)return fail('closed');p.buf.push(...b);return b.length},
  receive(h,cap) {const s=sockets.get(h);if(!s)return fail('closed');if(s.buf.length)return Uint8Array.from(s.buf.splice(0,cap));fail(s.eof?'disconnected':'would block');return null},
  hasdata(h,kind) {const s=sockets.get(h);if(!s)return fail('closed');return kind?s.queue.length?1:0:s.buf.length||s.eof?1:0},
  close(h,kind) {const s=sockets.get(h);if(!s)return 0;s.closed=true;if(kind)listener=0;else if(s.peer&&sockets.get(s.peer))sockets.get(s.peer).eof=true;return 0},
  last_error() {return error},
};
const Module=await factory({mgsSocketHost:host,locateFile:name=>fileURLToPath(new URL('../'+name,import.meta.url))});
const call=(name,ret,args=[],vals=[])=>Module.ccall(name,ret,args,vals);
const get=name=>{const b=new TextEncoder().encode(name),p=Module._malloc(b.length);try{Module.HEAPU8.set(b,p);return call('mgs_script_get_global_int','number',['number','number'],[p,b.length])}finally{Module._free(p)}};
const source=`
sandbox_ok=(io==nil and os==nil) and 1 or 0
surface_ok=0
local l=assert(socket.bind(nil,7777));assert(l:listen())
local c=assert(socket.tcp());assert(c:connect('arcade-peer',7777))
assert(c:send('abc')==3)
local a=assert(l:accept());assert(a:hasdata());assert(a:receive(7)=='abc')
assert(a:send('xy')==2);assert(c:receive(7)=='xy')
c:close();local v,e=a:receive(7);assert(v==nil and e=='disconnected')
a:close();l:close();surface_ok=1
`;
call('mgs_init',null,['number'],[1]);
try{
  if(call('mgs_script_init','number')!==0)throw Error('script init failed');
  const b=new TextEncoder().encode(source),p=Module._malloc(b.length);
  try{Module.HEAPU8.set(b,p);if(call('mgs_script_load','number',['number','number'],[p,b.length])!==0)throw Error('script load failed')}
  finally{Module._free(p)}
  if(get('sandbox_ok')!==1||get('surface_ok')!==1)throw Error('surface assertion failed');
  console.log(JSON.stringify({sandbox_ok:get('sandbox_ok'),surface_ok:get('surface_ok')}));
}finally{call('mgs_quit',null)}
