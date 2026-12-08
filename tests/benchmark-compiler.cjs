'use strict';

const { execFileSync } = require('node:child_process');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const assert = require('node:assert/strict');

const executables = process.argv.slice(2).map(file => path.resolve(file));
assert.equal(executables.length, 2, 'Укажите пути к двум версиям gazan.');
const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'gazan-bench-'));
const input = path.join(dir, 'Benchmark.gaz');
const runs = 21;

try {
    const source = ['класс Benchmark наследует Плагин:'];
    for (let block = 0; block < 4; ++block) {
        source.push('команда "test' + block + '":');
        for (let item = 0; item < 1000; ++item)
            source.push('    вывести "' + 'a'.repeat(90) + block + ':' + item + '"');
        source.push('конец команды');
    }
    source.push('конец класса');
    fs.writeFileSync(input, source.join('\n'), 'utf8');
    const samples = executables.map(() => []);
    function measure(executable) {
        const start = process.hrtime.bigint();
        execFileSync(executable, ['check', input], { windowsHide: true });
        return Number(process.hrtime.bigint() - start) / 1e6;
    }
    executables.forEach(measure);
    for (let i = 0; i < runs; ++i) {
        for (let j = 0; j < executables.length; ++j) {
            const index = (i + j) % executables.length;
            samples[index].push(measure(executables[index]));
        }
    }
    const summary = samples.map((times, index) => {
        times.sort((a, b) => a - b);
        return { executable: executables[index], minMs: times[0], medianMs: times[Math.floor(runs / 2)] };
    });
    console.log(JSON.stringify({ runs, bytes: fs.statSync(input).size, summary }, null, 2));
} finally {
    fs.unlinkSync(input);
    fs.rmdirSync(dir);
}
