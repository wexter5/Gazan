'use strict';

const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const os = require('node:os');
const path = require('node:path');
const vscode = require('vscode');

async function condition(check) {
    for (let attempt = 0; attempt < 50; ++attempt) {
        if (check()) return;
        await new Promise(resolve => setTimeout(resolve, 100));
    }
    throw new Error('Проверка редактора не завершилась.');
}

async function run() {
    const temporary = await fs.mkdtemp(path.join(os.tmpdir(), 'gazan-editor-test-'));
    const sourceFile = path.join(temporary, 'Проверка.gaz');
    const binary = path.join(temporary, 'Проверка.gazc');
    const source = [
        'класс Проверка наследует Плагин:',
        '    команда "проверка":',
        '        строка текст = "Привет!"',
        '        отправитель отправить сообщение текст',
        '    конец команды',
        'конец класса',
        ''
    ].join('\n');

    try {
        await fs.writeFile(sourceFile, source);
        const document = await vscode.workspace.openTextDocument(sourceFile);
        const editor = await vscode.window.showTextDocument(document);
        assert.equal(document.languageId, 'gazan');
        const extension = vscode.extensions.all.find(candidate => candidate.packageJSON.name === 'gazan');
        assert.ok(extension);
        await extension.activate();

        const symbols = await vscode.commands.executeCommand('vscode.executeDocumentSymbolProvider', document.uri);
        assert.equal(symbols[0].name, 'Проверка');
        assert.equal(symbols[0].children[0].name, '/проверка');

        const completions = await vscode.commands.executeCommand('vscode.executeCompletionItemProvider',
            document.uri, new vscode.Position(6, 0), undefined, 0);
        const labels = completions.items.map(item => typeof item.label === 'string' ? item.label : item.label.label);
        assert.ok(labels.includes('телепортироваться'));
        assert.ok(labels.includes('плагин'));

        const links = await vscode.commands.executeCommand('vscode.executeDefinitionProvider',
            document.uri, new vscode.Position(3, source.split('\n')[3].lastIndexOf('текст') + 1));
        assert.equal(links[0].range.start.line, 2);

        const literal = document.lineAt(2).text.indexOf('"');
        await editor.edit(builder => builder.replace(new vscode.Range(2, literal, 2, document.lineAt(2).text.length), '42'));
        await condition(() => vscode.languages.getDiagnostics(document.uri).some(item => item.code === 'GZ1004'));
        assert.equal(await fs.readFile(sourceFile, 'utf8'), source);

        await editor.edit(builder => builder.replace(new vscode.Range(2, literal, 2, document.lineAt(2).text.length), '"Собрано"'));
        await condition(() => !vscode.languages.getDiagnostics(document.uri).some(item => item.code === 'GZ1004'));
        await vscode.commands.executeCommand('gazan.buildFile');
        assert.equal((await fs.readFile(binary)).subarray(0, 4).toString('ascii'), 'GAZC');
        assert.ok((await fs.readFile(sourceFile, 'utf8')).includes('Собрано'));
        if (process.env.GAZAN_TEST_RESULT) await fs.writeFile(process.env.GAZAN_TEST_RESULT, 'passed\n');
    } finally {
        await fs.unlink(binary).catch(() => {});
        await fs.unlink(sourceFile).catch(() => {});
        await fs.rmdir(temporary).catch(() => {});
    }
}

module.exports = { run };
