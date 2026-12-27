// Carries the iPhone Webcam stream over the USB cable instead of Wi-Fi.
// Listens on this PC only and tunnels to the phone through Apple's USB service.
// Usage: node usb-forward.js [localPort] [phonePort]   (both default to 5005)
const net = require('net');
const localPort = Number(process.argv[2] || 5005);
const phonePort = Number(process.argv[3] || 5005);

function request(sock, fields) {
  const body = Object.entries(fields).map(([k, v]) =>
    `<key>${k}</key>` + (typeof v === 'number' ? `<integer>${v}</integer>` : `<string>${v}</string>`)).join('');
  const xml = Buffer.from('<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict>' + body +
    '<key>ClientVersionString</key><string>usb-forward</string><key>ProgName</key><string>usb-forward</string></dict></plist>');
  const head = Buffer.alloc(16);
  [16 + xml.length, 1, 8, 1].forEach((n, i) => head.writeUInt32LE(n, i * 4));
  return new Promise((resolve, reject) => {
    let buf = Buffer.alloc(0);
    const done = (fn, v) => {
      sock.off('data', onData); sock.off('error', onError); sock.off('close', onClose);
      sock.pause(); fn(v);
    };
    const onData = d => {
      buf = Buffer.concat([buf, d]);
      if (buf.length < 4 || buf.length < buf.readUInt32LE(0)) return;
      const len = buf.readUInt32LE(0);
      const rest = buf.subarray(len);
      done(resolve, buf.subarray(16, len).toString());
      if (rest.length) sock.unshift(rest);
    };
    const onError = e => done(reject, e);
    const onClose = () => done(reject, new Error('Apple USB service closed the connection'));
    sock.on('data', onData); sock.on('error', onError); sock.on('close', onClose);
    sock.resume();
    sock.write(Buffer.concat([head, xml]));
  });
}

const open = () => new Promise((resolve, reject) => {
  const s = net.connect(27015, '127.0.0.1', () => { s.off('error', reject); s.setNoDelay(true); resolve(s); });
  s.once('error', reject);
});

async function usbDevice() {
  const s = await open();
  try {
    const xml = await request(s, { MessageType: 'ListDevices' });
    for (const part of xml.split('<key>Properties</key>').slice(1)) {
      const id = part.match(/<key>DeviceID<\/key>\s*<integer>(\d+)/);
      if (id && /<key>ConnectionType<\/key>\s*<string>USB</.test(part)) return Number(id[1]);
    }
  } finally { s.destroy(); }
  throw new Error('no iPhone found on USB. Plug it in, unlock it and tap Trust');
}

async function tunnel() {
  const id = await usbDevice();
  const s = await open();
  try {
    const swapped = ((phonePort & 0xff) << 8) | (phonePort >> 8);
    const xml = await request(s, { MessageType: 'Connect', DeviceID: id, PortNumber: swapped });
    const code = Number((xml.match(/<key>Number<\/key>\s*<integer>(\d+)/) || [])[1]);
    if (code === 3) throw new Error('iPhone found, but the iPhone Webcam app is not open on it');
    if (code !== 0) throw new Error(`Apple USB service returned code ${code}`);
    return s;
  } catch (e) { s.destroy(); throw e; }
}

let last = '';
const log = m => { if (m !== last) console.log(last = m); };

net.createServer({ pauseOnConnect: true }, async client => {
  client.setNoDelay(true);
  client.on('error', () => client.destroy());
  try {
    const phone = await tunnel();
    if (client.destroyed) return phone.destroy();
    log('Connected over USB');
    phone.on('error', () => phone.destroy());
    phone.on('close', () => { client.destroy(); log('Disconnected'); });
    client.on('close', () => phone.destroy());
    client.pipe(phone);
    phone.pipe(client);
  } catch (e) { log('Waiting: ' + e.message); client.destroy(); }
}).on('error', e => { console.error('Cannot start: ' + e.message); process.exit(1); })
  .listen(localPort, '127.0.0.1', () => console.log(`Ready. In iPhone Webcam, connect to 127.0.0.1 (port ${localPort})`));
