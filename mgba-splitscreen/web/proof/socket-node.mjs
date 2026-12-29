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
  receive(h,cap) {const s=sockets.get(h);if(!s)return fail('closed');if(s.buf.length){const b=s.buf.splice(0,cap);return Uint8Array.from(b)}fail(s.eof?'disconnected':'would block');return null},
  hasdata(h,kind) {const s=sockets.get(h);if(!s)return fail('closed');if(kind)return s.queue.length?1:0;if(s.buf.length)return 1;if(s.eof)return fail('disconnected');return 0},
  close(h,kind) {const s=sockets.get(h);if(!s)return 0;if(kind){listener=0;for(const p of s.queue)host.close(p,0)}else if(s.peer&&sockets.get(s.peer))sockets.get(s.peer).eof=true;sockets.delete(h);return 0},
  last_error() {return error},
};
const Module=await factory({mgsSocketHost:host,locateFile:name=>fileURLToPath(new URL('../'+name,import.meta.url))});
const call=(name,ret,args=[],vals=[])=>Module.ccall(name,ret,args,vals);
const get=name=>{const b=new TextEncoder().encode(name),p=Module._malloc(b.length);try{Module.HEAPU8.set(b,p);return call('mgs_script_get_global_int','number',['number','number'],[p,b.length])}finally{Module._free(p)}};
const source=`
sandbox_ok=(io==nil and os==nil) and 1 or 0
surface_ok=0
gc_skipped=0
local function failed(v,e) assert(v==nil and type(e)=='string' and #e>0) end
local l=assert(socket.bind(nil,7777));assert(l:listen())
assert(socket._live()==1)
local lv,le=l:connect('arcade-peer',7777);failed(lv,le);assert(le=='invalid state')
local fresh=assert(socket.tcp())
local fv,fe=fresh:send('x');failed(fv,fe);assert(fe=='invalid state')
fv,fe=fresh:receive(1);failed(fv,fe);assert(fe=='invalid state')
assert(fresh:hasdata()==false)
local fresh_errors=0
fresh:add('error',function() fresh_errors=fresh_errors+1 end)
for i=1,3 do fresh:poll() end
assert(fresh_errors==0)
fresh:close();assert(socket._live()==1)
local c=assert(socket.tcp());assert(c:connect('arcade-peer',7777))
assert(c._s==nil and c._kind==nil and c._callbacks==nil and c._closed==nil)
assert(c:send('abc')==3)
local a=assert(l:accept());assert(a:hasdata());assert(a:receive(7)=='abc')
assert(a:send('xy')==2);assert(c:receive(7)=='xy')
c:close();local v,e=a:receive(7);assert(v==nil and e=='disconnected')
a:close();assert(socket._live()==1)
for i=1,2000 do
  local x=assert(socket.tcp());assert(x:connect('arcade-peer',7777))
  local y=assert(l:accept());assert(x:close());assert(y:close())
end
assert(socket._live()==1)
for i=1,2000 do local x=assert(socket.tcp());assert(x:close()) end
assert(socket._live()==1)
for i=1,2000 do local x,e=l:accept();failed(x,e) end
assert(socket._live()==1)
for i=1,2000 do local x,e=socket.bind(nil,7777);failed(x,e) end
assert(socket._live()==1)
local retry=assert(socket.tcp())
local bad,err=retry:connect('arcade-peer',7778);failed(bad,err)
assert(retry:connect('arcade-peer',7777))
local accepted=assert(l:accept())
local again,msg=retry:connect('arcade-peer',7777);failed(again,msg)
assert(msg=='invalid state')
assert(retry:send('retry')==5 and accepted:receive(5)=='retry')
accepted:close();retry:close();assert(socket._live()==1)
local sender=assert(socket.connect('arcade-peer',7777))
local receiver=assert(l:accept())
local received=0
receiver:add('received',function() received=received+1 end)
assert(sender:send('one')==3)
for i=1,5 do receiver:poll() end
assert(received==1)
assert(receiver:receive(3)=='one');receiver:poll()
assert(sender:send('two')==3);receiver:poll();assert(received==2)
assert(receiver:receive(3)=='two');receiver:poll()
local consumed={}
receiver:add('received',function(s)
  local data=s:receive(1)
  if data then consumed[#consumed+1]=data end
end)
assert(sender:send('AB')==2)
receiver:poll();receiver:poll()
assert(received==4 and consumed[1]=='A' and consumed[2]=='B')
sender:close()
local errors=0
receiver:add('error',function() errors=errors+1 end)
for i=1,5 do receiver:poll() end
assert(errors==1)
receiver:close();assert(socket._live()==1)
local shut=assert(socket.tcp());assert(socket._live()==2)
assert(shut:close() and shut:close());assert(socket._live()==1)
local methods={function()return shut:listen()end,function()return shut:accept()end,
  function()return shut:connect('arcade-peer',7777)end,function()return shut:send('x')end,
  function()return shut:receive(1)end,function()return shut:hasdata()end,
  function()return shut:add('received',function()end)end,function()return shut:remove(1)end,
  function()return shut:poll()end}
for _,method in ipairs(methods) do local x,e=method();failed(x,e);assert(e=='closed') end
if collectgarbage then
  local function drop()
    local orphan=assert(socket.connect('arcade-peer',7777))
    assert(socket._live()==2)
  end
  drop();collectgarbage('collect')
  assert(socket._live()==1)
  local queued=assert(l:accept());queued:close();assert(socket._live()==1)
else gc_skipped=1 end
l:close();assert(socket._live()==0);surface_ok=1
`;
call('mgs_init',null,['number'],[1]);
try{
  if(call('mgs_script_init','number')!==0)throw Error('script init failed');
  const b=new TextEncoder().encode(source),p=Module._malloc(b.length);
  try{Module.HEAPU8.set(b,p);if(call('mgs_script_load','number',['number','number'],[p,b.length])!==0)throw Error('script load failed')}
  finally{Module._free(p)}
  if(get('sandbox_ok')!==1||get('surface_ok')!==1)throw Error('surface assertion failed');
  if(sockets.size!==0)throw Error(`host sessions remain: ${sockets.size}`);
  console.log(JSON.stringify({sandbox_ok:get('sandbox_ok'),surface_ok:get('surface_ok'),gc_skipped:get('gc_skipped'),host_live:sockets.size}));
}finally{call('mgs_quit',null)}
