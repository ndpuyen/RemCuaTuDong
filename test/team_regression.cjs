const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const root = path.resolve(__dirname, '..');
const nodes = JSON.parse(fs.readFileSync(path.join(root, 'nodered/RemCuaTuDong.json'), 'utf8'));
const byid = new Map(nodes.map(n => [n.id, n]));
let checks = 0;
function test(name, fn) { fn(); checks++; console.log('PASS:', name); }
const compiled = source => new Function('msg', 'context', 'flow', 'node', 'env', 'Date', source);
const runController = compiled(byid.get('d1895798adb5f32b').func);
const closed = () => ({position:0,target:0,status:'CLOSED',moving:false,jammed:false,
    awaiting_command:false,limit_open:false,limit_closed:true,fault:'NONE'});
const opened = () => ({...closed(),position:100,target:100,status:'OPEN',limit_open:true,limit_closed:false});
const partial = () => ({...closed(),position:50,target:50,status:'PARTIAL',limit_closed:false});
function store() { const data = new Map(); return {get:k=>data.get(k), set:(k,v)=>data.set(k,v)}; }
function harness(fn = runController, start = 100000) {
    let now = start, device = opened();
    const context = store(), flow = store(), commands = [], warnings = [];
    class Clock extends Date { constructor(...args) { super(...(args.length ? args : [now])); } static now() { return now; } }
    const node = {status(){},warn:m=>warnings.push(m),error:m=>{throw Error(m);}};
    const h = {context,flow,commands,warnings,Clock,node,
        get state() { return context.get('curtain'); },
        get now() { return now; },
        set now(v) { now=v; },
        send(topic, payload, fields={}) {
            const out=fn({topic:'remcuatudong/'+topic,payload,...fields},context,flow,node,{get:()=>undefined},Clock);
            if (out?.[0]) commands.push(out[0]);
            return out;
        },
        live(d=device) { device=d; return h.send('state',JSON.stringify(d)); },
        advance(ms, beat=true) { now+=ms; if(beat) h.live(); },
        tick() { return h.send('controller/tick',''); },
        ready(d=opened()) { h.send('availability','ONLINE'); h.send('event/jam','CLEARED'); h.live(d); return h; },
        resync(d=device) { h.send('controller/resync',''); h.live(d); }
    };
    return h;
}
test('three complete tabs, shared configurations, reciprocal Links and resolved groups',()=>{
    assert.equal(nodes.length,byid.size);
    assert.equal(nodes.filter(n=>n.type==='tab').length,3);
    for(const n of nodes) {
        if(n.z) assert.equal(byid.get(n.z)?.type,'tab',n.id);
        if(n.g) assert.equal(byid.get(n.g)?.type,'group',n.id);
        for(const id of (n.wires||[]).flat()) assert(byid.has(id),'wire '+id);
        for(const id of n.nodes||[]) assert(byid.has(id),'group '+id);
        for(const id of n.links||[]) assert(byid.get(id)?.links?.includes(n.id),'Link '+id);
        for(const field of ['broker','bot','client']) {
            if(n.type!=='mqtt-broker' && n.type!=='telegram bot' && n[field]) assert(byid.has(n[field]),field);
        }
        if(n.type==='function') compiled(n.func);
    }
});
test('one heartbeat, one command output, no automatic motion/reset inject, credentials blank',()=>{
    assert.equal(nodes.filter(n=>n.type==='inject'&&n.topic==='remcuatudong/controller/heartbeat').length,1);
    assert.equal(nodes.filter(n=>n.type==='mqtt out'&&n.topic==='remcuatudong/command').length,1);
    for(const n of nodes) {
        if(n.type==='mqtt out') assert.equal(String(n.retain),'false');
        if(n.type==='inject'&&/request\/manual|command/.test(n.topic||'')) assert.equal(n.once,false);
        if(n.type==='blynk-iot-client') {assert.equal(n.key,'');assert.equal(n.enabled,false);}
        if(n.type==='telegram bot') assert(!n.token&&!n.chatids&&!n.usernames);
    }
});
test('retained snapshots and legacy position cannot establish readiness',()=>{
    const h=harness(); h.send('availability','ONLINE'); h.send('state',opened(),{retain:true});
    h.send('position','100'); h.send('status','OPEN'); h.send('request/manual','CLOSE');
    assert(!h.state.ready);assert.equal(h.commands.length,0);h.live();assert(h.state.ready);
});
test('fresh manual command uses exact 30s TTL and non-retained output',()=>{
    const h=harness().ready(); h.send('request/manual','SET:50',{ttlMs:3600000});
    assert.equal(h.state.manual.until,h.now+30000);assert.equal(h.commands[0].payload,'SET:50');
    assert.equal(h.commands[0].retain,false);
});
test('malformed/retained manual commands cannot change target',()=>{
    const h=harness().ready();for(const p of ['SET:101','SET:-1','50abc',{},null,true]) h.send('request/manual',p);
    h.send('request/manual','CLOSE',{retain:true});assert.equal(h.commands.length,0);
});
test('moving JSON or raw position is not completion ACK',()=>{
    const h=harness().ready();h.send('request/manual','SET:50');h.advance(1);
    h.live({...partial(),moving:true,status:'MOVING_CLOSE'});h.send('position',50);h.send('status','PARTIAL');
    assert(h.state.sent);h.advance(1);h.live(partial());assert.equal(h.state.sent,null);
});
test('0/100 completion requires its own endpoint switch',()=>{
    const h=harness().ready(partial());h.send('request/manual','OPEN');h.advance(1);
    h.live({...opened(),limit_open:false});assert(h.state.sent);h.advance(1);h.live(opened());assert.equal(h.state.sent,null);
});
test('JAMMED cancels manual/schedule/hot/light; clear does not replay old intent',()=>{
    const h=harness().ready();h.send('sensor/temperature',31);h.send('request/manual','SET:50');
    h.send('request/schedule','CLOSE',{validUntil:h.now+60000});h.send('event/jam','JAMMED');
    const count=h.commands.length;h.send('request/manual','OPEN');h.send('sensor/temperature',35);
    assert(!h.state.manual&&!h.state.schedule&&!h.state.hot&&!h.state.sent);
    h.send('event/jam','CLEARED');h.live({...closed(),status:'STOPPED',awaiting_command:true});h.tick();
    assert.equal(h.commands.length,count);h.send('request/manual','SET:50');assert.equal(h.commands.at(-1).payload,'SET:50');
});
test('jammed full state locks even when retained; healthy state alone cannot clear latch',()=>{
    const h=harness().ready();h.send('state',{...opened(),status:'JAMMED',jammed:true,awaiting_command:true,fault:'ENDPOINT_TIMEOUT'},{retain:true});
    h.live();h.send('request/manual','CLOSE');assert(h.state.jammed);assert.equal(h.commands.length,0);
});
test('ADC must stay in the same band for 3s before commanding',()=>{
    const h=harness().ready();h.send('sensor/light',1000);h.advance(2999);h.tick();assert.equal(h.commands.length,0);
    h.advance(1);h.tick();assert.equal(h.commands.at(-1).payload,'CLOSE');
});
test('neutral ADC cancels both candidate and previous automatic decision',()=>{
    const h=harness().ready();h.send('sensor/light',1000);h.advance(2000);h.send('sensor/light',1800);
    h.advance(2000);h.tick();assert.equal(h.commands.length,0);assert.equal(h.state.pending,null);
    h.send('sensor/light',1000);h.advance(3000);h.tick();h.send('sensor/light',1800);assert.equal(h.state.automatic,null);
});
test('ADC freshness boundary is 5000ms, and stale gap restarts 3s hold',()=>{
    const h=harness().ready();h.send('sensor/light',1000);h.advance(5000);h.tick();assert.equal(h.state.adc,1000);
    h.advance(1);h.tick();assert.equal(h.state.adc,null);assert.equal(h.state.automatic,null);
    h.send('sensor/light',2500);h.advance(2999);h.tick();assert(h.state.pending);h.advance(1);h.tick();assert.equal(h.state.automatic,'OPEN');
});
test('invalid ADC and LDR fault transition invalidate old light state',()=>{
    for(const value of [null,true,{},'',4096,'abc']) {
        const h=harness().ready();h.send('sensor/light',1000);h.send('sensor/light',value);h.advance(3000);h.tick();
        assert.equal(h.commands.length,0);assert.equal(h.state.pending,null);
    }
    const h=harness().ready();h.send('sensor/light',1000);h.send('event/fault','LDR_SIM_FAULT_ON');h.advance(3000);h.tick();
    assert.equal(h.commands.length,0);h.send('event/fault','LDR_SIM_FAULT_OFF');h.tick();assert.equal(h.commands.length,0);
});
test('temperature hysteresis: >=30 hot, <=28 clear, 28..30 preserves previous state',()=>{
    const h=harness().ready();h.send('sensor/temperature',29);assert(!h.state.hot);
    h.send('sensor/temperature','30°C');assert(h.state.hot);assert.equal(h.commands.at(-1).payload,'CLOSE');
    h.send('sensor/temperature',29);assert(h.state.hot);h.send('sensor/temperature',{temperature:28});assert(!h.state.hot);
    h.send('sensor/temperature',29);assert(!h.state.hot);
});
test('temperature is invalidated by malformed payload or stale >15s',()=>{
    const h=harness().ready();h.send('sensor/temperature',31);h.send('sensor/temperature',null);assert(!h.state.hot);
    h.resync();h.send('sensor/temperature',31);
    for(let i=0;i<8;i++) h.advance(2000);h.tick();assert(!h.state.hot);assert.equal(h.state.temperature,null);
});
test('priority manual > schedule > temperature > light; jam always blocks',()=>{
    const h=harness().ready(partial());h.send('request/manual','OPEN');
    h.send('request/schedule','CLOSE',{validUntil:h.now+60000});h.send('sensor/temperature',31);h.send('sensor/light',2500);
    h.advance(3000);h.tick();assert.equal(h.commands.length,1);assert.equal(h.commands[0].payload,'OPEN');
    h.live(opened());h.advance(1);h.live(opened());assert.equal(h.state.sent,null);
    for(let i=0;i<14;i++) h.advance(2000);h.tick();assert.equal(h.commands.at(-1).payload,'CLOSE');
    h.send('event/jam','JAMMED');const count=h.commands.length;h.tick();assert.equal(h.commands.length,count);
});
test('schedule rejects old, distant or intermediate requests',()=>{
    const h=harness().ready();for(const [p,t] of [['CLOSE',h.now],['CLOSE',h.now+60001],['SET:50',h.now+30000]]) h.send('request/schedule',p,{validUntil:t});
    assert.equal(h.state.schedule,null);assert.equal(h.commands.length,0);
});
test('schedule overrides opposite temperature/light; temperature overrides opposite light',()=>{
    const h=harness().ready(partial());
    h.send('request/schedule','OPEN',{validUntil:h.now+60000});
    h.send('sensor/temperature',31);h.send('sensor/light',1000);h.advance(3000);h.tick();
    assert.equal(h.commands.length,1);assert.equal(h.commands[0].payload,'OPEN');
    const t=harness().ready(partial());t.send('sensor/temperature',31);t.send('sensor/light',2500);
    t.advance(3000);t.tick();assert.equal(t.commands.length,1);assert.equal(t.commands[0].payload,'CLOSE');
});
test('device freshness >7s and OFFLINE cancel old requests',()=>{
    const h=harness().ready();h.send('request/manual','SET:50');h.advance(7001,false);h.tick();assert(!h.state.ready&&!h.state.manual&&!h.state.sent);
    h.live();h.send('request/manual','CLOSE');h.send('availability','OFFLINE');assert(!h.state.ready&&!h.state.manual);
});
test('ACK timeout has no automatic retry and requires resync/new request',()=>{
    const h=harness().ready();h.send('request/manual','CLOSE');for(let i=0;i<15;i++) h.advance(2000);
    h.tick();assert(h.state.ackTimeout);assert.equal(h.commands.length,1);h.live();h.send('request/manual','SET:50');assert.equal(h.commands.length,1);
    h.resync();assert(!h.state.manual);h.send('request/manual','SET:50');assert.equal(h.commands.length,2);
});
test('MQTT reconnect status cancels old intent without clearing physical jam',()=>{
    const h=harness().ready();h.send('request/manual','CLOSE');h.send('',null,{status:{source:{id:'mqtt'},text:'disconnected'}});
    assert(!h.state.ready&&!h.state.online&&!h.state.sent&&!h.state.manual);
});
test('schedule emits once per VN day, carries 60s deadline and skips startup catch-up',()=>{
    const h=harness(compiled(byid.get('cc22000000000006').func),Date.parse('2026-11-22T05:59:59+07:00'));
    h.send('schedule/tick','');h.now+=1000;const a=h.send('schedule/tick','');assert.equal(a[0].payload,'OPEN');assert.equal(a[0].validUntil,h.now+60000);
    assert.equal(h.send('schedule/tick',''),null);
    const r=harness(compiled(byid.get('cc22000000000006').func),Date.parse('2026-11-22T18:00:01+07:00'));assert.equal(r.send('schedule/tick',''),null);
});
test('schedule emits CLOSE at 18:00 and a new OPEN on the next VN day',()=>{
    const h=harness(compiled(byid.get('cc22000000000006').func),Date.parse('2026-11-22T17:59:59+07:00'));
    h.send('schedule/tick','');h.now+=1000;assert.equal(h.send('schedule/tick','')[0].payload,'CLOSE');
    h.now=Date.parse('2026-11-23T06:00:00+07:00');assert.equal(h.send('schedule/tick','')[0].payload,'OPEN');
    assert.equal(h.send('schedule/tick',''),null);
});
const voice=compiled(byid.get('a4a3357ea7e2b3cb').func);
const voiceMessage=text=>({req:{headers:{host:'127.0.0.1:1880',origin:'http://127.0.0.1:1880'},socket:{remoteAddress:'127.0.0.1'}},payload:{transcript:text}});
test('Voice recognizes đóng hết/mở nửa/mở hết, routes manual 30s and rejects wrong origin',()=>{
    for(const [text,p] of [['đóng hết',0],['mở nửa',50],['mở hết',100]]) {
        const out=voice(voiceMessage(text),store(),store(),{status(){}},{},Date);
        assert.equal(out[0].payload,'SET:'+p);assert.equal(out[0].topic,'remcuatudong/request/manual');assert.equal(out[1].statusCode,200);
    }
    const m=voiceMessage('mở hết');m.req.headers.origin='https://foreign.example';assert.equal(voice(m,store(),store(),{}, {},Date)[1].statusCode,403);
});
test('Voice HTML and embedded browser JavaScript compile',()=>{
    const page=byid.get('ad3e5e10d7b233e1');const out=new Function('msg',page.func)({});assert.equal(typeof out.payload,'string');
    const scripts=[...out.payload.matchAll(/<script\b[^>]*>([\s\S]*?)<\/script>/gi)];assert(scripts.length);
    for(const s of scripts) new Function(s[1]);
});
test('Telegram status marks retained/offline snapshots as unconfirmed',()=>{
    const h=harness(compiled(byid.get('b8bd0e44824ecd2b').func));h.send('state',opened(),{retain:true});h.send('availability','ONLINE');
    const query=compiled(byid.get('021a4c2d70c7fbec').func);
    const msg={payload:{chatId:123,type:'message',content:'/trangthai'}};
    assert(query(msg,store(),h.flow,{}, {},h.Clock).payload.content.includes('CHƯA XÁC NHẬN'));
    h.send('state',opened());assert(h.flow.get('curtain_status').liveAt===h.now);
});
test('Telegram deduplicates JAMMED, ignores retained events and keeps TEST separate',()=>{
    const h=harness(compiled(byid.get('c4cdaa85f25786fe').func));h.flow.set('telegram_chatId',123);
    const jam={...closed(),jammed:true,status:'JAMMED',awaiting_command:true,fault:'ENDPOINT_TIMEOUT'};
    assert.equal(h.send('event/jam','JAMMED'),null);assert.equal(h.send('state',jam,{retain:true}),null);
    assert(h.send('state',jam));assert.equal(h.send('state',jam),null);assert(h.send('state',closed()));assert.equal(h.send('state',closed()),null);
    const f=compiled(byid.get('c4cdaa85f25786fe').func);assert(f({payload:'TEST_JAM'},h.context,h.flow,h.node,{},h.Clock));
    assert.equal(h.context.get('deviceJamActive'),false);assert.equal(h.context.get('testJamActive'),true);
});
console.log(`PASS: ${checks} group integration regression checks; no live hardware/cloud services.`);
