// Real Node-RED runtime + minimal simulated MQTT broker/device on loopback only.
// No public broker, ESP32, Blynk or Telegram credentials are accessed.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const os = require('node:os');
const http = require('node:http');
const net = require('node:net');
const {createRequire} = require('node:module');
const globalRoot = process.env.REM_CUA_NODE_RED_ROOT ||
  path.join(process.env.APPDATA || '', 'npm/node_modules/node-red');
const dep = createRequire(path.join(globalRoot, 'package.json'));
const RED = dep('./lib/red.js');
const mqtt = dep('mqtt');
const packet = dep('mqtt-packet');
const root = path.resolve(__dirname, '..');
const output = path.join(root, 'test/NODE_RED_RUNTIME_RESULT.json');
const userDir = fs.mkdtempSync(path.join(os.tmpdir(), 'sv2-nodered-test-'));
const sockets = new Set(), clients = new Map(), retained = new Map();
const commands = [], errors = [], checks = [];
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
async function until(check, description, timeout = 6000) {
  const deadline = Date.now() + timeout;
  while (Date.now() < deadline) { if (check()) return; await sleep(30); }
  throw Error('Timeout: ' + description);
}
const listen = server => new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
const matches = (filter, topic) => filter.endsWith('/#') ? topic.startsWith(filter.slice(0, -1)) : filter === topic;
function write(socket, data) { if (!socket.destroyed) socket.write(packet.generate(data)); }
function broadcast(topic, payload) {
  for (const [socket, subscriptions] of clients) {
    if (subscriptions.some(filter => matches(filter, topic)))
      write(socket, {cmd: 'publish', topic, payload, qos: 0, retain: false});
  }
}
const broker = net.createServer(socket => {
  sockets.add(socket); clients.set(socket, []);
  socket.on('close', () => {sockets.delete(socket); clients.delete(socket);});
  socket.on('error', () => {});
  const parser = packet.parser(); socket.on('data', data => parser.parse(data));
  parser.on('error', error => errors.push('broker parser: ' + error.message));
  parser.on('packet', p => {
    if (p.cmd === 'connect') {
      socket.sv2ClientId = p.clientId;
      write(socket, {cmd: 'connack', returnCode: 0, sessionPresent: false});
    }
    else if (p.cmd === 'subscribe') {
      clients.get(socket).push(...p.subscriptions.map(s => s.topic));
      write(socket, {cmd: 'suback', messageId: p.messageId, granted: p.subscriptions.map(() => 0)});
      for (const [topic, payload] of retained) {
        if (p.subscriptions.some(s => matches(s.topic, topic)))
          write(socket, {cmd: 'publish', topic, payload, qos: 0, retain: true});
      }
    } else if (p.cmd === 'publish') {
      if (p.retain) retained.set(p.topic, p.payload);
      broadcast(p.topic, p.payload);
    } else if (p.cmd === 'pingreq') write(socket, {cmd: 'pingresp'});
    else if (p.cmd === 'disconnect') socket.end();
  });
});
const express = dep('express');
const app = express();
const server = http.createServer(app);
const telegramMessages = [], blynkWrites = [];
let virtual, started = false;
let deviceState = {position: 0, target: 0, status: 'CLOSED', moving: false, jammed: false,
  awaiting_command: false, limit_open: false, limit_closed: true, fault: 'NONE'};
function publish(topic, value, retain = false) {
  virtual.publish('remcuatudong/' + topic, typeof value === 'object' ? JSON.stringify(value) : String(value), {retain});
}
function snapshot() { publish('state', deviceState, true); }
const ctrl = () => RED.nodes.getNode('d1895798adb5f32b');
const status = () => ctrl()?.context().get('curtain');
function check(name, condition) { assert(condition, name); checks.push(name); console.log('PASS:', name); }

async function voice(text, origin) {
  const base = 'http://127.0.0.1:' + server.address().port;
  return fetch(base + '/smartcurtain-voice/command', {method:'POST',
    headers:{'Content-Type':'application/json', Origin:origin || base},
    body:JSON.stringify({transcript:text})});
}
function receive(id, message={}) {
  const node=RED.nodes.getNode(id); assert(node, 'Node is running: '+id); node.receive(message);
}
(async () => {
  try {
    await listen(broker); await listen(server);
    const port = broker.address().port;
    virtual = mqtt.connect('mqtt://127.0.0.1:' + port, {protocolVersion:4,clientId:'sv2-test-device',reconnectPeriod:0});
    await new Promise((resolve,reject)=>{virtual.once('connect',resolve);virtual.once('error',reject);});
    await new Promise((resolve,reject)=>virtual.subscribe('remcuatudong/#',error=>error?reject(error):resolve()));
    virtual.on('message',(topic,payload,p)=>{
      if(topic==='remcuatudong/controller/heartbeat'&&payload.toString()==='ALIVE') snapshot();
      if(topic==='remcuatudong/command') commands.push({payload:payload.toString(),retain:p.retain,at:Date.now()});
    });
    publish('availability','ONLINE',true);publish('event/jam','CLEARED',true);snapshot();
    const nodes=JSON.parse(fs.readFileSync(path.join(root,'nodered/RemCuaTuDong.json'),'utf8'))
      .filter(n=>n.type!=='telegram bot');
    for(const n of nodes) {
      if(n.type==='mqtt-broker') {n.broker='127.0.0.1';n.port=String(port);}
      if(n.type==='tab') n.disabled=false;
      if(n.type==='global-config') n.modules={};
      // Test boundary only: Telegram network nodes are replaced by a local sink.
      // Cache/query/alerts and their real wiring remain unchanged.
      if(n.type==='telegram receiver') Object.assign(n,{type:'function',func:'return msg;',outputs:2,initialize:'',finalize:''});
      if(n.type==='telegram sender') Object.assign(n,{type:'function',func:'global.get("telegramSink").push(msg.payload); return null;',outputs:1,initialize:'',finalize:''});
    }
    fs.writeFileSync(path.join(userDir,'flows.json'),JSON.stringify(nodes));
    RED.init(server, {...require('../nodered/settings-remcua.cjs'),
      userDir, flowFile:'flows.json', httpAdminRoot:false,httpNodeRoot:'/',
      nodesDir:[path.join(root,'.node-red-remcua/node_modules/node-red-contrib-blynk-iot/nodes')],
      credentialSecret:'local-test-only',mqttReconnectTime:300,
      functionGlobalContext:{telegramSink:telegramMessages},
      logging:{console:{level:'off'},capture:{level:'warn',handler(){return log=>{
        if(log.level<=20) errors.push(String(log.msg));
      };}}}});
    app.use(RED.httpNode);
    await RED.start(); started=true;
    await until(()=>status()?.ready,'full combined flow synchronization');
    check('actual combined JSON starts 3 tabs on Node-RED '+RED.version()+' and synchronizes through MQTT',true);
    check('startup publishes no motion/reset command',commands.length===0);
    const client=RED.nodes.getNode('1423a1dbdc23e763');assert(client);
    check('actual Blynk palette loads with remote connection disabled',client.enabled===false);
    client.virtualWrite=(pin,payload)=>blynkWrites.push({pin:String(pin),payload:String(payload)});
    client.ping=()=>{}; // Test-only: no TLS socket exists for the local sink.
    client.logged=true; // Test-only local sink; enabled=false prevents TLS connection.
    const page=await fetch('http://127.0.0.1:'+server.address().port+'/smartcurtain-voice');
    check('original Voice page is served by actual HTTP In/Function/Response nodes',page.status===200 && (await page.text()).includes('SpeechRecognition'));
    const response=await voice('m\u1edf n\u1eeda');const json=await response.json();
    await until(()=>commands.length===1,'HTTP voice -> Link -> arbiter -> MQTT');
    check('Voice HTTP POST travels across tabs and sends SET:50 retain=false',response.status===200&&json.command==='SET:50'&&commands[0].payload==='SET:50'&&!commands[0].retain);
    deviceState={...deviceState,position:50,target:50,status:'MOVING_OPEN',moving:true,limit_closed:false};snapshot();await sleep(150);
    check('MOVING at the requested position is not an ACK',!!status().sent);
    deviceState={...deviceState,status:'PARTIAL',moving:false};snapshot();
    await until(()=>status()?.sent===null,'partial completion ACK');
    check('fresh complete PARTIAL state acknowledges Voice command',status().device.position===50);
    const bad=await voice('m\u1edf h\u1ebft','https://foreign.example');await sleep(150);
    check('Voice rejects foreign Origin without MQTT side effect',bad.status===403&&commands.length===1);
    RED.nodes.getNode('e34f82d2ceb7db26').send({payload:['100']});
    await until(()=>commands.length===2,'Blynk V3 node -> normalization -> Link -> arbiter');
    check('Blynk V3 request uses the same manual arbiter',commands.at(-1).payload==='OPEN');
    publish('position',100);publish('status','OPEN');await sleep(150);
    check('legacy display feedback does not acknowledge an endpoint',!!status().sent);
    deviceState={...deviceState,position:100,target:100,status:'OPEN',limit_open:true};snapshot();
    await until(()=>!status()?.sent,'complete endpoint ACK');
    await until(()=>blynkWrites.some(x=>x.pin==='5'&&x.payload==='100'),'MQTT actual-position feedback -> Blynk V5 writer');
    check('Blynk V5 display is driven from MQTT feedback, independent of the V3 request',true);
    receive('021a4c2d70c7fbec',{payload:{chatId:123,type:'message',content:'/trangthai'}});
    await until(()=>telegramMessages.length===1,'Telegram query -> local sink');
    check('Telegram status query uses fresh shared device state',telegramMessages[0].content.includes('100%')&&telegramMessages[0].content.includes('ONLINE'));
    publish('event/jam','JAMMED',true);
    deviceState={...deviceState,status:'JAMMED',jammed:true,awaiting_command:true,fault:'ENDPOINT_TIMEOUT'};snapshot();
    await until(()=>status()?.jammed,'jam lock');
    await until(()=>telegramMessages.length===2,'Telegram jam alert');
    snapshot();snapshot();receive('6db1c54e2040c198');await sleep(200);
    check('JAMMED blocks real manual Inject and repeated snapshots produce one Telegram alert',commands.length===2&&telegramMessages.length===2&&!status().manual&&!status().sent);
    deviceState={...deviceState,status:'STOPPED',jammed:false,awaiting_command:true,fault:'NONE'};
    publish('event/jam','CLEARED',true);snapshot();
    await until(()=>status()?.ready,'clear synchronization');
    await until(()=>telegramMessages.length===3,'Telegram clear alert');await sleep(150);
    check('CLEARED holds stopped and produces one recovery notice; no prior command replay',commands.length===2&&telegramMessages.length===3);
    receive('827d6b55ec983bb2');await until(()=>commands.length===3,'fresh manual after reset');
    deviceState={...deviceState,position:50,target:50,status:'PARTIAL',awaiting_command:false,limit_open:false};snapshot();
    await until(()=>!status()?.sent,'post-reset ACK');
    check('new real Inject is accepted after clear',commands.at(-1).payload==='SET:50');
    ctrl().receive({topic:'remcuatudong/request/schedule',payload:'CLOSE',validUntil:Date.now()+60000});await sleep(100);
    check('live schedule request is wired but manual retains priority',status().schedule?.command==='CLOSE'&&commands.length===3);
    receive('cc22000000000003');snapshot();await until(()=>status()?.ready&&!status()?.manual,'resync');
    publish('sensor/temperature','31');await until(()=>commands.length===4,'temperature MQTT input -> Link -> arbiter');
    check('actual temperature route triggers CLOSE at 31C',commands.at(-1).payload==='CLOSE'&&status().hot);
    deviceState={...deviceState,position:0,target:0,status:'CLOSED',limit_closed:true};snapshot();await until(()=>!status()?.sent,'temperature CLOSE ACK');
    publish('sensor/temperature','29');await until(()=>status()?.temperature===29,'29C');check('29C keeps HOT hysteresis',status().hot);
    publish('sensor/temperature','28');await until(()=>!status()?.hot,'28C');check('28C releases HOT',true);
    const baseline=commands.length;
    publish('sensor/light','2500');const adcTimer=setInterval(()=>publish('sensor/light','2500'),350);
    try{await until(()=>commands.length>baseline,'actual 3s hold and periodic tick',5500);}finally{clearInterval(adcTimer);}
    check('fresh ADC stream through Main Links/tick sends OPEN after 3s',commands.at(-1).payload==='OPEN');
    deviceState={...deviceState,position:100,target:100,status:'OPEN',limit_closed:false,limit_open:true};snapshot();await until(()=>!status()?.sent,'light OPEN ACK');
    await until(()=>status()?.adc===null&&status()?.automatic===null,'real stale ADC timer',6500);
    check('real 1s monitoring clears lighting intent after >5s without ADC',true);
    publish('availability','OFFLINE',true);await until(()=>status()?.online===false,'offline');
    check('OFFLINE cancels synchronization and old requests',!status().ready&&!status().manual&&!status().schedule);
    publish('availability','ONLINE',true);publish('event/jam','CLEARED',true);snapshot();await until(()=>status()?.ready,'online');
    receive('6db1c54e2040c198');await until(()=>commands.at(-1)?.payload==='CLOSE','manual before transport drop');const before=commands.length;
    for(const socket of sockets)if(socket.sv2ClientId!=='sv2-test-device')socket.destroy();
    await until(()=>status()?.ready===false,'MQTT transport disconnected');
    await until(()=>status()?.ready===true,'MQTT reconnect/state',10000);
    check('real broker reconnect waits for live state without replaying old manual request',commands.length===before&&!status().manual&&!status().sent);
    check('no runtime Function/node errors',errors.length===0);
    fs.writeFileSync(output,JSON.stringify({result:'PASS_LOCAL_RUNTIME',nodeRedVersion:RED.version(),nodeVersion:process.version,
      checks,errors,boundary:'Loopback MQTT/device; Blynk remote disabled with local write sink; Telegram receiver/sender replaced by local functions in TEST ONLY.',
      limitation:'Not actual ESP32/Wokwi, public broker, Blynk cloud, microphone/speech recognition, Telegram delivery or SV2 machine.'},null,2)+'\n');
  }finally{
    const client=RED.nodes.getNode('1423a1dbdc23e763');
    if(client) {client.logged=false;clearInterval(client.pinger);}
    if(started)await RED.stop();
    if(virtual)await new Promise(resolve=>virtual.end(true,resolve));
    for(const socket of sockets)socket.destroy();
    await new Promise(resolve=>broker.close(resolve));await new Promise(resolve=>server.close(resolve));
  }
})().catch(error=>{console.error(error);if(errors.length)console.error(errors);process.exitCode=1;});
