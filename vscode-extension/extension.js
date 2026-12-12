'use strict';

const { execFile } = require('node:child_process');
const fs = require('node:fs/promises');
const os = require('node:os');
const path = require('node:path');
const { promisify } = require('node:util');
const vscode = require('vscode');

const runProcess = promisify(execFile);
const language = [{ language: 'gazan', scheme: 'file' }, { language: 'gazan', scheme: 'untitled' }];
const maxSourceBytes = 1024 * 1024;
const identifier = /[A-Za-zА-Яа-яЁё_][A-Za-zА-Яа-яЁё_0-9]*/u;
const terms = [
    'package', 'import', 'public', 'class', 'extends', 'version', 'on', 'enable', 'disable', 'start',
    'command', 'permission', 'event', 'as', 'priority', 'ignoreCancelled', 'route', 'method',
    'let', 'if', 'else', 'while', 'repeat', 'return', 'true', 'false', 'null', 'log', 'print', 'exit', 'readLine',
    'discordGetMe', 'discordSend', 'discordMessages', 'telegramGetMe', 'telegramSend', 'telegramUpdates',
    'argCount', 'arg', 'args', 'sender', 'server', 'plugin', 'state', 'this', 'services',
    'newObject', 'openDatabase', 'publishResource', 'findResource', 'javaClass', 'newJava', 'javaProxy', 'javaCast',
    'schedule', 'isPlayer', 'list', 'text', 'requestBody', 'reply', 'ask', 'spawn', 'randomTeleport',
    'пакет', 'подключить', 'библиотеку', 'открытый', 'класс', 'наследует', 'конец', 'класса',
    'при', 'включении', 'выключении', 'событии', 'как', 'команда', 'команды',
    'разрешение', 'пусть', 'истина', 'ложь', 'плюс', 'вывести', 'журнал',
    'отправитель', 'отправить', 'сообщение', 'получить', 'игрока',
    'телепортироваться', 'случайно', 'спавн', 'радиусе', 'запросе', 'ответить', 'тело',
    'запроса', 'спросить', 'модель', 'запросом', 'текст', 'html', 'жсон',
    'запуске', 'напечатать', 'читать', 'аргумент', 'аргументов', 'завершить',
    'если', 'иначе', 'выполнить', 'вернуть', 'вызове', 'приоритет', 'пропускатьОтменённые',
    'сервер', 'плагин', 'состояние', 'вызвавший', 'аргументы', 'событие', 'методЯва',
    'ничего', 'классЯва', 'создатьЯва', 'обработчикЯва', 'типЯва',
    'версия', 'метод', 'этот', 'создать', 'объект', 'вызвать', 'свойство',
    'записать', 'увеличить', 'запланировать', 'через', 'тиков', 'равно',
    'установить', 'отменить', 'разослать', 'выдать', 'ВыходИгрока', 'РазрушениеБлока', 'УстановкаБлока'
];
const types = ['string', 'int', 'bool', 'Plugin', 'PlayerJoin', 'PlayerQuit', 'BlockBreak', 'BlockPlace',
    'строка', 'целое', 'логическое', 'Игрок', 'Плагин', 'ВходИгрока'];

function isLocalSource(document) {
    return document.languageId === 'gazan' && document.uri.scheme === 'file'
        && !document.isUntitled && ['.gaz', '.gazlib'].includes(path.extname(document.fileName));
}

async function usable(file) {
    try {
        await fs.access(file, process.platform === 'win32' ? fs.constants.F_OK : fs.constants.X_OK);
        return (await fs.stat(file)).isFile();
    } catch {
        return false;
    }
}

async function compilerPath(context) {
    const configured = vscode.workspace.getConfiguration('gazan').get('compilerPath').trim();
    if (configured) {
        if (!path.isAbsolute(configured) || !await usable(configured))
            throw new Error('В настройке Gazan › Compiler Path укажите абсолютный путь к компилятору.');
        return configured;
    }
    const executable = process.platform === 'win32' ? 'gazan.exe' : 'gazan';
    if (process.arch === 'x64' && (process.platform === 'win32' || process.platform === 'linux')) {
        const bundled = context.asAbsolutePath(path.join('runtime', executable));
        if (await usable(bundled)) return bundled;
        if (process.platform === 'linux') {
            try {
                const details = await fs.lstat(bundled);
                // VSIX archives created on Windows may omit the Linux execute bit.
                if (details.isFile() && !(details.mode & 0o100)) {
                    await fs.chmod(bundled, (details.mode & 0o777) | 0o100);
                    if (await usable(bundled)) return bundled;
                }
            } catch {
                // A universal package can use the compiler already installed on PATH.
            }
        }
    }
    for (const dir of (process.env.PATH ?? '').split(path.delimiter)) {
        if (!path.isAbsolute(dir)) continue;
        const candidate = path.join(dir, executable);
        if (await usable(candidate)) return candidate;
    }
    throw new Error('Компилятор Gazan не найден. Вызовите «Gazan: Выбрать компилятор».');
}

async function invoke(context, command, file, signal) {
    const executable = await compilerPath(context);
    try {
        const result = await runProcess(executable, [command, file], {
            encoding: 'utf8',
            windowsHide: true,
            timeout: 8000,
            maxBuffer: 256 * 1024,
            signal
        });
        return { ok: true, output: result.stdout.trim() };
    } catch (error) {
        if (signal?.aborted) throw error;
        if (error.killed) throw new Error('Компилятор не завершился за 8 секунд.');
        if (typeof error.code === 'number')
            return { ok: false, output: error.stderr.trim() || 'Компиляция завершилась ошибкой.' };
        throw new Error('Не удалось запустить компилятор Gazan. Проверьте путь и права выполнения.');
    }
}

async function checkSource(context, document, signal) {
    if (!document.isDirty) return invoke(context, 'check', document.fileName, signal);

    const source = document.getText();
    if (Buffer.byteLength(source, 'utf8') > maxSourceBytes)
        return { ok: false, output: 'Исходный файл превышает 1 МиБ.' };

    // Preserve the basename because Gazan checks it against the class name.
    const directory = await fs.mkdtemp(path.join(os.tmpdir(), 'gazan-'));
    const snapshot = path.join(directory, path.basename(document.fileName));
    const siblings = new Set([snapshot]);
    try {
        await fs.writeFile(snapshot, source, { encoding: 'utf8', mode: 0o600 });
        for (const [, kind, name] of source.matchAll(/(?:^|;)[ \t]*(?:подключить|import)[ \t]+(класс|библиотеку|class|library)[ \t]+([A-Za-zА-Яа-яЁё_][A-Za-zА-Яа-яЁё_0-9]*)/gmu)) {
            const fileName = name + (kind === 'библиотеку' || kind === 'library' ? '.gazlib' : '.gaz');
            const original = path.join(path.dirname(document.fileName), fileName);
            const copy = path.join(directory, fileName);
            if (siblings.has(copy)) continue;
            siblings.add(copy);
            try {
                const info = await fs.stat(original);
                if (info.isFile() && info.size <= maxSourceBytes) await fs.copyFile(original, copy);
            } catch (error) {
                if (error.code !== 'ENOENT') throw error;
            }
        }
        return await invoke(context, 'check', snapshot, signal);
    } finally {
        await Promise.all([...siblings].map(file => fs.unlink(file).catch(() => {})));
        await fs.rmdir(directory).catch(() => {});
    }
}

function diagnosticsFor(document, result) {
    if (result.ok) return [];
    const detail = /^Ошибка: [^\r\n]+:(\d+):(\d+): (GZ\d+): (.+)$/u.exec(result.output);
    if (!detail) {
        const message = result.output.split(/\r?\n/u)[0];
        return [new vscode.Diagnostic(document.lineAt(0).range, message, vscode.DiagnosticSeverity.Error)];
    }
    const [, line, column, code, message] = detail;
    const row = Math.min(document.lineCount - 1, Math.max(0, Number(line) - 1));
    const text = document.lineAt(row).text;
    const characters = Array.from(text);
    const index = Math.max(0, Number(column) - 1);
    const offset = characters.slice(0, index).join('').length;
    const start = new vscode.Position(row, offset);
    const end = start.translate(0, characters[index]?.length ?? 0);
    const range = document.getWordRangeAtPosition(start, identifier) ?? new vscode.Range(start, end);
    const diagnostic = new vscode.Diagnostic(range, message, vscode.DiagnosticSeverity.Error);
    diagnostic.code = code;
    return [diagnostic];
}

function outline(document) {
    const children = [];
    let className;
    let classStart;
    let classEnd;
    let handler;

    for (let i = 0; i < document.lineCount; ++i) {
        const line = document.lineAt(i);
        const symbol = /^\s*(?:(?:открытый|public)\s+)?(?:класс|class)\s+([A-Za-zА-Яа-яЁё_][A-Za-zА-Яа-яЁё_0-9]*)/u.exec(line.text);
        if (symbol) {
            className = symbol[1];
            classStart = line.range;
            continue;
        }
        if (/^\s*конец\s+класса(?:\s|$)/u.test(line.text)) classEnd = line.range.end;
        const command = /^\s*(?:команда|command)\s+"((?:\\.|[^"\\])+)"\s*(?:(?:разрешение|permission)\s+"[^"]*"\s*)?[:{]/u.exec(line.text);
        const event = /^\s*((?:on|method|route)\s+[^{}]+?)\s*\{|^\s*(при\s+(?:включении|выключении|запуске|событии\s+ВходИгрока|запросе\s+"[^"]+"))(?=\s|:)/u.exec(line.text);
        if (command || event) {
            if (handler) children.push(handler);
            handler = new vscode.DocumentSymbol(command ? '/' + command[1] : event[1] ?? event[2], '',
                vscode.SymbolKind.Method, line.range, line.range);
        } else if (handler && /^\s*конец(?:\s+команды)?(?:\s*(?:#|\/\/).*)?\s*$/u.test(line.text)) {
            handler.range = new vscode.Range(handler.range.start, line.range.end);
            children.push(handler);
            handler = undefined;
        }
    }

    if (handler) children.push(handler);
    if (!className) return children;
    const end = classEnd ?? document.lineAt(document.lineCount - 1).range.end;
    const result = new vscode.DocumentSymbol(className, '', vscode.SymbolKind.Class,
        new vscode.Range(classStart.start, end), classStart);
    result.children = children;
    return [result];
}

function definition(document, position) {
    const tokens = /"(?:\\.|[^"\\])*(?:"|$)|(?:#|\/\/).*|[A-Za-zА-Яа-яЁё_][A-Za-zА-Яа-яЁё_0-9]*/gu;
    const token = Array.from(document.lineAt(position.line).text.matchAll(tokens))
        .find(item => position.character >= item.index && position.character < item.index + item[0].length);
    if (!token || !identifier.test(token[0][0])) return;

    for (let row = position.line - 1; row >= 0; --row) {
        const { text } = document.lineAt(row);
        if (/^\s*(?:при|команда|конец|on|command|method|route)(?:\s|:|$)/u.test(text)) break;
        const declaration = /^\s*(?:let|string|int|bool|пусть|строка|целое|логическое|Игрок)\s+([A-Za-zА-Яа-яЁё_][A-Za-zА-Яа-яЁё_0-9]*)\s*=/du.exec(text);
        if (declaration?.[1] !== token[0]) continue;
        const [start, end] = declaration.indices[1];
        return new vscode.Location(document.uri, new vscode.Range(row, start, row, end));
    }
}

function activate(context) {
    const collection = vscode.languages.createDiagnosticCollection('gazan');
    const pending = new Map();

    function clear(document) {
        const key = document.uri.toString();
        const job = pending.get(key);
        if (!job) return;
        clearTimeout(job.timer);
        job.controller.abort();
        pending.delete(key);
    }

    async function validate(document, showResult = false) {
        clear(document);
        if (!vscode.workspace.isTrusted || !isLocalSource(document)) return;
        const key = document.uri.toString();
        const version = document.version;
        const controller = new AbortController();
        const job = { controller };
        pending.set(key, job);
        try {
            const result = await checkSource(context, document, controller.signal);
            if (controller.signal.aborted || document.version !== version) return;
            const diagnostics = diagnosticsFor(document, result);
            for (const diagnostic of diagnostics) diagnostic.source = 'Gazan';
            collection.set(document.uri, diagnostics);
            if (showResult && result.ok) vscode.window.setStatusBarMessage('Gazan: ошибок нет', 3000);
        } catch (error) {
            if (controller.signal.aborted) return;
            collection.delete(document.uri);
            if (showResult) vscode.window.showErrorMessage(error.message);
        } finally {
            if (pending.get(key) === job) pending.delete(key);
        }
    }

    function schedule(document) {
        clear(document);
        if (!vscode.workspace.isTrusted || !isLocalSource(document)) return;
        pending.set(document.uri.toString(), {
            controller: new AbortController(),
            timer: setTimeout(() => { void validate(document); }, 400)
        });
    }

    function activeSource() {
        const document = vscode.window.activeTextEditor?.document;
        if (!vscode.workspace.isTrusted) {
            vscode.window.showWarningMessage('Для запуска компилятора Gazan требуется доверие к рабочей папке.');
        } else if (!document || !isLocalSource(document)) {
            vscode.window.showWarningMessage('Откройте сохранённый локальный файл .gaz или .gazlib.');
        } else {
            return document;
        }
    }

    const refresh = () => vscode.workspace.textDocuments.forEach(schedule);
    context.subscriptions.push(
        collection,
        { dispose() {
            for (const job of pending.values()) {
                clearTimeout(job.timer);
                job.controller.abort();
            }
            pending.clear();
        } },
        vscode.workspace.onDidOpenTextDocument(schedule),
        vscode.workspace.onDidSaveTextDocument(schedule),
        vscode.workspace.onDidCloseTextDocument(document => {
            clear(document);
            collection.delete(document.uri);
        }),
        vscode.workspace.onDidChangeTextDocument(({ document, contentChanges }) => {
            if (!contentChanges.length) return;
            if (vscode.workspace.getConfiguration('gazan', document.uri).get('checkOnType')) schedule(document);
            else clear(document);
        }),
        vscode.workspace.onDidGrantWorkspaceTrust(refresh),
        vscode.workspace.onDidChangeConfiguration(event => {
            if (event.affectsConfiguration('gazan')) refresh();
        }),
        vscode.languages.registerDocumentSymbolProvider(language, { provideDocumentSymbols: outline }),
        vscode.languages.registerDefinitionProvider(language, { provideDefinition: definition }),
        vscode.languages.registerCompletionItemProvider(language, {
            provideCompletionItems() {
                return [
                    ...terms.map(term => new vscode.CompletionItem(term, vscode.CompletionItemKind.Keyword)),
                    ...types.map(type => new vscode.CompletionItem(type, vscode.CompletionItemKind.Class))
                ];
            }
        }),
        vscode.commands.registerCommand('gazan.checkFile', async () => {
            const document = activeSource();
            if (document) await validate(document, true);
        }),
        vscode.commands.registerCommand('gazan.buildFile', async () => {
            const document = activeSource();
            if (!document || (document.isDirty && !await document.save())) return;
            try {
                const result = await invoke(context, 'compile', document.fileName);
                if (result.ok) {
                    const message = result.output ? 'Gazan: создан ' + path.basename(result.output) : 'Gazan: класс проверен';
                    vscode.window.setStatusBarMessage(message, 4000);
                } else {
                    await validate(document);
                    vscode.window.showErrorMessage('Gazan: ' + result.output);
                }
            } catch (error) {
                vscode.window.showErrorMessage(error.message);
            }
        }),
        vscode.commands.registerCommand('gazan.chooseCompiler', async () => {
            const selected = await vscode.window.showOpenDialog({
                canSelectMany: false,
                openLabel: 'Выбрать компилятор Gazan'
            });
            if (selected) {
                await vscode.workspace.getConfiguration('gazan')
                    .update('compilerPath', selected[0].fsPath, vscode.ConfigurationTarget.Global);
            }
        })
    );
    refresh();
}

module.exports = { activate };
