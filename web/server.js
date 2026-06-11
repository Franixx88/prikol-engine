// Простой мост: HTTP для статики + WebSocket для UCI.
// Зависимостей нет — только встроенные модули Node.
const http = require('http');
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const { spawn } = require('child_process');

const ROOT = __dirname;
// CHESS_ENGINE задаёт бинарь; по умолчанию engine_next_bin (NEXT 0.2, ~2800).
const ENGINE = process.env.CHESS_ENGINE
    ? path.resolve(process.env.CHESS_ENGINE)
    : path.join(ROOT, '..', 'engine_next_bin');
const PORT = process.env.PORT || 8080;

const MIME = {
    '.html': 'text/html; charset=utf-8',
    '.js': 'application/javascript; charset=utf-8',
    '.css': 'text/css; charset=utf-8',
    '.svg': 'image/svg+xml',
};

const server = http.createServer((req, res) => {
    let p = req.url === '/' ? '/index.html' : req.url;
    p = p.split('?')[0];
    const fp = path.join(ROOT, p);
    if (!fp.startsWith(ROOT)) { res.writeHead(403); return res.end(); }
    fs.readFile(fp, (err, data) => {
        if (err) { res.writeHead(404); return res.end('not found'); }
        res.writeHead(200, { 'Content-Type': MIME[path.extname(fp)] || 'application/octet-stream' });
        res.end(data);
    });
});

// Минимальный WebSocket-сервер (RFC 6455).
server.on('upgrade', (req, socket) => {
    const key = req.headers['sec-websocket-key'];
    if (!key) return socket.destroy();
    const accept = crypto.createHash('sha1')
        .update(key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11')
        .digest('base64');
    socket.write(
        'HTTP/1.1 101 Switching Protocols\r\n' +
        'Upgrade: websocket\r\n' +
        'Connection: Upgrade\r\n' +
        `Sec-WebSocket-Accept: ${accept}\r\n\r\n`
    );
    handleWS(socket);
});

function sendWS(socket, text) {
    const data = Buffer.from(text, 'utf8');
    let header;
    if (data.length < 126) {
        header = Buffer.from([0x81, data.length]);
    } else if (data.length < 65536) {
        header = Buffer.alloc(4);
        header[0] = 0x81; header[1] = 126;
        header.writeUInt16BE(data.length, 2);
    } else {
        header = Buffer.alloc(10);
        header[0] = 0x81; header[1] = 127;
        header.writeBigUInt64BE(BigInt(data.length), 2);
    }
    socket.write(Buffer.concat([header, data]));
}

function handleWS(socket) {
    console.log('[ws] client connected, spawning engine');
    const engine = spawn(ENGINE, [], { stdio: ['pipe', 'pipe', 'inherit'] });
    let engBuf = '';
    engine.stdout.on('data', chunk => {
        engBuf += chunk.toString('utf8');
        let i;
        while ((i = engBuf.indexOf('\n')) >= 0) {
            const line = engBuf.slice(0, i).trim();
            engBuf = engBuf.slice(i + 1);
            if (line) sendWS(socket, line);
        }
    });
    engine.on('exit', () => {
        console.log('[ws] engine exited');
        try { socket.end(); } catch (_) {}
    });

    let buf = Buffer.alloc(0);
    socket.on('data', chunk => {
        buf = Buffer.concat([buf, chunk]);
        while (true) {
            if (buf.length < 2) return;
            const b1 = buf[0], b2 = buf[1];
            const opcode = b1 & 0x0F;
            const masked = (b2 & 0x80) === 0x80;
            let len = b2 & 0x7F;
            let offset = 2;
            if (len === 126) { if (buf.length < 4) return; len = buf.readUInt16BE(2); offset = 4; }
            else if (len === 127) { if (buf.length < 10) return; len = Number(buf.readBigUInt64BE(2)); offset = 10; }
            if (!masked) { socket.destroy(); return; }
            if (buf.length < offset + 4 + len) return;
            const mask = buf.slice(offset, offset + 4);
            const payload = Buffer.alloc(len);
            for (let i = 0; i < len; ++i) payload[i] = buf[offset + 4 + i] ^ mask[i % 4];
            buf = buf.slice(offset + 4 + len);

            if (opcode === 0x8) { engine.kill(); socket.end(); return; }
            if (opcode === 0x1) {
                const text = payload.toString('utf8');
                engine.stdin.write(text + '\n');
            }
        }
    });
    socket.on('close', () => { try { engine.kill(); } catch (_) {} });
    socket.on('error', () => { try { engine.kill(); } catch (_) {} });
}

server.listen(PORT, () => {
    console.log(`http://localhost:${PORT}`);
});
