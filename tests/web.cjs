'use strict';

const assert = require('node:assert/strict');
const { execFileSync, spawn } = require('node:child_process');
const fs = require('node:fs/promises');
const http = require('node:http');
const os = require('node:os');
const path = require('node:path');
const readline = require('node:readline');
const { once } = require('node:events');

async function main() {
    const [executable, example] = process.argv.slice(2);
    const directory = await fs.mkdtemp(path.join(os.tmpdir(), 'gazan-web-'));
    const source = path.join(directory, path.basename(example));
    const module = source.replace(/\.gaz$/, '.gazc');
    let prompt;
    const model = http.createServer(async (request, response) => {
        let body = '';
        for await (const chunk of request) body += chunk;
        prompt = { method: request.method, path: request.url, body: JSON.parse(body) };
        response.writeHead(200, { 'Content-Type': 'application/json' });
        response.end(JSON.stringify({ response: 'Проверка модели' }));
    });
    let app;
    try {
        await fs.copyFile(example, source);
        execFileSync(executable, ['compile', source], { cwd: directory });
        model.listen(0, '127.0.0.1');
        await once(model, 'listening');
        app = spawn(executable, ['serve', module, '0'], {
            cwd: directory,
            env: { ...process.env, PATH: '', GAZAN_VM_JAR: 'missing.jar',
                GAZAN_OLLAMA: '1', GAZAN_OLLAMA_PORT: String(model.address().port) },
            stdio: ['ignore', 'pipe', 'pipe']
        });
        app.stderr.on('data', data => process.stderr.write(data));
        const lines = readline.createInterface({ input: app.stdout });
        const base = await new Promise((resolve, reject) => {
            const timer = setTimeout(() => reject(new Error('Server did not start')), 5000);
            lines.on('line', line => {
                if (!line.startsWith('Gazan HTTP: ')) return;
                clearTimeout(timer);
                resolve(line.slice('Gazan HTTP: '.length));
            });
            app.once('exit', code => {
                clearTimeout(timer);
                reject(new Error('Server exited with ' + code));
            });
        });
        async function verify(route, status, media, content, options = {}) {
            const result = await fetch(new URL(route, base), { ...options, signal: AbortSignal.timeout(4000) });
            const body = await result.text();
            assert.equal(result.status, status, body);
            assert.ok(result.headers.get('content-type').startsWith(media), body);
            assert.ok(body.includes(content), body);
            return result.headers;
        }
        await verify('/', 200, 'text/html', '<h1>Веб-приложение на Gazan</h1>');
        await verify('/api/status?check=true', 200, 'application/json', '"готово":true');
        await verify('/api/missing', 404, 'text/plain', 'не найден');
        const headers = await verify('/api/echo', 405, 'text/plain', 'не поддерживается');
        assert.equal(headers.get('allow'), 'POST');
        await verify('/api/echo', 200, 'text/plain', 'Получено: Привет', { method: 'POST', body: 'Привет' });
        await verify('/api/echo', 413, 'text/plain', '8192', { method: 'POST', body: 'a'.repeat(8193) });
        await verify('/api/echo', 400, 'text/plain', 'UTF-8', { method: 'POST', body: Buffer.from([255]) });
        await verify('/api/status', 403, 'text/plain', 'локальные запросы', { headers: { Origin: 'https://example.com' } });
        const sample = 'Строка "один"\nдва';
        await verify('/api/ai', 200, 'application/json', 'Проверка модели', { method: 'POST', body: sample });
        assert.deepEqual(prompt, {
            method: 'POST', path: '/api/generate',
            body: { model: 'llama3.2', prompt: sample, stream: false, options: { num_predict: 128 } }
        });
    } finally {
        if (app && app.exitCode === null && app.signalCode === null) {
            const exited = once(app, 'exit');
            app.kill();
            await exited;
        }
        model.closeAllConnections();
        await new Promise(resolve => model.close(resolve));
        await fs.rm(directory, { recursive: true, force: true });
    }
}
main().catch(error => {
    console.error(error);
    process.exitCode = 1;
});
