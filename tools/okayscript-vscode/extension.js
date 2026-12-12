// OkayScript for VS Code (docs/scripting/okayscript_systems_design.md, section 31). Our own code, written from the
// VS Code extension API reference (vscode.languages providers, tasks, diagnostics) and the Language Server Protocol
// specification 3.17 (base protocol and the requests okayscript lsp answers). It uses no npm package: the language
// client below is ours, a few hundred lines over the child process's standard input and output.
'use strict';

const vscode = require('vscode');
const childProcess = require('child_process');
const fs = require('fs');
const path = require('path');

let client = null;
let output = null;
// The server's semantic token legend (okayscript lsp's initialize answer); VS Code needs one when the provider is
// registered, so the extension registers the same names and maps the server's numbers through them.
const kTokenTypes = ['namespace', 'type', 'struct', 'enum', 'interface', 'typeParameter', 'parameter', 'variable',
    'property', 'enumMember', 'function', 'method', 'keyword', 'string', 'number'];
const kTokenModifiers = ['declaration', 'readonly', 'defaultLibrary'];
let semanticLegend = { types: kTokenTypes, modifiers: kTokenModifiers };

// ---- Where okayscript.exe is

function okayscriptPath() {
    const configured = vscode.workspace.getConfiguration('okayscript').get('path');
    if (configured) return configured;
    if (process.platform === 'win32' && process.env.LOCALAPPDATA) {
        const installed = path.join(process.env.LOCALAPPDATA, 'OkaySpace', 'Tools', 'okayscript.exe');
        if (fs.existsSync(installed)) return installed;
    }
    return process.platform === 'win32' ? 'okayscript.exe' : 'okayscript';
}

// ---- The language client: JSON-RPC 2.0 messages after "Content-Length: N\r\n\r\n" headers

class Client {
    constructor(exe) {
        this.nextId = 1;
        this.pending = new Map();
        this.buffer = Buffer.alloc(0);
        this.ready = null;
        this.diagnostics = vscode.languages.createDiagnosticCollection('okayscript');
        this.proc = childProcess.spawn(exe, ['lsp'], { stdio: ['pipe', 'pipe', 'pipe'] });
        this.proc.on('error', (e) => {
            vscode.window.showErrorMessage('OkayScript: could not start "' + exe + ' lsp": ' + e.message +
                '. Set okayscript.path in the settings to the full path of okayscript.exe.');
            this.failAll(e);
        });
        this.proc.on('exit', (code) => {
            output.appendLine('okayscript lsp ended (exit code ' + code + ')');
            this.failAll(new Error('the language server ended'));
            this.proc = null;
        });
        this.proc.stderr.on('data', (d) => output.append(d.toString()));
        this.proc.stdout.on('data', (d) => this.onData(d));
    }

    failAll(e) {
        for (const p of this.pending.values()) p.reject(e);
        this.pending.clear();
    }

    send(message) {
        if (!this.proc) return;
        const body = Buffer.from(JSON.stringify(message), 'utf8');
        this.proc.stdin.write('Content-Length: ' + body.length + '\r\n\r\n');
        this.proc.stdin.write(body);
    }

    request(method, params) {
        const id = this.nextId++;
        return new Promise((resolve, reject) => {
            this.pending.set(id, { resolve, reject });
            this.send({ jsonrpc: '2.0', id, method, params });
        });
    }

    notify(method, params) {
        this.send({ jsonrpc: '2.0', method, params });
    }

    onData(chunk) {
        this.buffer = Buffer.concat([this.buffer, chunk]);
        for (;;) {
            const end = this.buffer.indexOf('\r\n\r\n');
            if (end < 0) return;
            const header = this.buffer.slice(0, end).toString('ascii');
            const m = /content-length:\s*(\d+)/i.exec(header);
            if (!m) {
                this.buffer = this.buffer.slice(end + 4);
                continue;
            }
            const length = parseInt(m[1], 10);
            if (this.buffer.length < end + 4 + length) return;
            const body = this.buffer.slice(end + 4, end + 4 + length).toString('utf8');
            this.buffer = this.buffer.slice(end + 4 + length);
            let message;
            try {
                message = JSON.parse(body);
            } catch (e) {
                output.appendLine('unreadable message from okayscript lsp: ' + e.message);
                continue;
            }
            this.onMessage(message);
        }
    }

    onMessage(message) {
        if (message.id !== undefined && message.method === undefined) {
            const p = this.pending.get(message.id);
            if (!p) return;
            this.pending.delete(message.id);
            if (message.error) p.reject(new Error(message.error.message));
            else p.resolve(message.result);
            return;
        }
        if (message.method === 'textDocument/publishDiagnostics') {
            const uri = vscode.Uri.parse(message.params.uri);
            this.diagnostics.set(uri, message.params.diagnostics.map(toDiagnostic));
        } else if (message.id !== undefined) {
            // a request from the server: none is expected, so say so
            this.send({ jsonrpc: '2.0', id: message.id, error: { code: -32601, message: 'not supported by this client' } });
        }
    }

    start() {
        this.ready = this.request('initialize', {
            processId: process.pid,
            clientInfo: { name: 'okayscript-vscode' },
            rootUri: vscode.workspace.workspaceFolders ? vscode.workspace.workspaceFolders[0].uri.toString() : null,
            initializationOptions: { fileKind: vscode.workspace.getConfiguration('okayscript').get('fileKind') || 'auto' },
            capabilities: {
                general: { positionEncodings: ['utf-16'] },
                textDocument: {
                    synchronization: { didSave: false },
                    hover: { contentFormat: ['markdown', 'plaintext'] },
                    completion: { completionItem: { snippetSupport: false } },
                    definition: {},
                    documentSymbol: { hierarchicalDocumentSymbolSupport: true },
                    formatting: {},
                    rename: { prepareSupport: true },
                    references: {},
                    documentHighlight: {},
                    signatureHelp: { signatureInformation: { parameterInformation: { labelOffsetSupport: false } } },
                    codeAction: { codeActionLiteralSupport: { codeActionKind: { valueSet: ['quickfix'] } } },
                    semanticTokens: { requests: { full: true }, formats: ['relative'], tokenTypes: [], tokenModifiers: [] },
                    inlayHint: {},
                    foldingRange: {},
                    codeLens: {},
                    publishDiagnostics: {}
                },
                workspace: { symbol: {} }
            }
        }).then((result) => {
            const legend = result && result.capabilities && result.capabilities.semanticTokensProvider
                ? result.capabilities.semanticTokensProvider.legend : null;
            if (legend && semanticLegend) {
                semanticLegend.types = legend.tokenTypes;
                semanticLegend.modifiers = legend.tokenModifiers;
            }
            this.notify('initialized', {});
            for (const doc of vscode.workspace.textDocuments) this.didOpen(doc);
        });
        return this.ready;
    }

    didOpen(doc) {
        if (doc.languageId !== 'okayscript') return;
        this.notify('textDocument/didOpen', {
            textDocument: { uri: doc.uri.toString(), languageId: 'okayscript', version: doc.version, text: doc.getText() }
        });
    }

    // Each edit as its range and new text (the server takes TextDocumentSyncKind.Incremental); VS Code gives the
    // changes of one event in the order they apply, each against the text the one before it left.
    didChange(doc, changes) {
        if (doc.languageId !== 'okayscript') return;
        const contentChanges = changes && changes.length
            ? changes.map((c) => ({
                range: { start: { line: c.range.start.line, character: c.range.start.character },
                         end: { line: c.range.end.line, character: c.range.end.character } },
                text: c.text }))
            : [{ text: doc.getText() }];
        this.notify('textDocument/didChange', {
            textDocument: { uri: doc.uri.toString(), version: doc.version }, contentChanges });
    }

    // A request about a whole document, after the server is ready; `fallback` when it fails.
    async whole(method, doc, extra, fallback) {
        if (!this.ready || !this.proc) return fallback;
        await this.ready;
        try {
            const r = await this.request(method, Object.assign({ textDocument: { uri: doc.uri.toString() } }, extra || {}));
            return r === null || r === undefined ? fallback : r;
        } catch (e) {
            return fallback;
        }
    }

    didClose(doc) {
        if (doc.languageId !== 'okayscript') return;
        this.notify('textDocument/didClose', { textDocument: { uri: doc.uri.toString() } });
        this.diagnostics.delete(doc.uri);
    }

    // A request about a position in a document, after the server is ready; null when it fails.
    async at(method, doc, position) {
        if (!this.ready || !this.proc) return null;
        await this.ready;
        try {
            return await this.request(method, {
                textDocument: { uri: doc.uri.toString() },
                position: { line: position.line, character: position.character }
            });
        } catch (e) {
            return null;
        }
    }

    async stop() {
        if (!this.proc) return;
        try {
            await Promise.race([this.request('shutdown', null), new Promise((r) => setTimeout(r, 1000))]);
            this.notify('exit', null);
        } catch (e) {
            // the server is gone already
        }
        const proc = this.proc;
        setTimeout(() => { if (proc && proc.exitCode === null) proc.kill(); }, 1000);
        this.diagnostics.dispose();
    }
}

// ---- From protocol objects to VS Code's (protocol kinds count from 1, VS Code's enums from 0)

function toRange(r) {
    return new vscode.Range(r.start.line, r.start.character, r.end.line, r.end.character);
}

function toDiagnostic(d) {
    const severity = typeof d.severity === 'number' ? d.severity - 1 : vscode.DiagnosticSeverity.Error;
    const out = new vscode.Diagnostic(toRange(d.range), d.message, severity);
    if (d.code !== undefined) out.code = d.code;
    out.source = d.source || 'okayscript';
    return out;
}

function toSymbol(s) {
    const out = new vscode.DocumentSymbol(s.name, s.detail || '', s.kind - 1, toRange(s.range), toRange(s.selectionRange));
    out.children = (s.children || []).map(toSymbol);
    return out;
}

// ---- Build, Run, Check and Run as Script (the VM): okayscript.exe in a task, so its output and its errors show in VS Code

async function runCommand(command) {
    const editor = vscode.window.activeTextEditor;
    if (!editor || editor.document.languageId !== 'okayscript') {
        vscode.window.showWarningMessage('OkayScript: open a .okay file first.');
        return;
    }
    const doc = editor.document;
    if (doc.isUntitled) {
        vscode.window.showWarningMessage('OkayScript: save the file first.');
        return;
    }
    if (doc.isDirty) await doc.save();
    const file = doc.uri.fsPath;
    const args = [command, file];
    const target = vscode.workspace.getConfiguration('okayscript').get('target');
    if (target && command === 'build') args.push('--target', target);
    const definition = { type: 'okayscript', command };
    const folder = vscode.workspace.getWorkspaceFolder(doc.uri) || vscode.TaskScope.Workspace;
    const task = new vscode.Task(definition, folder, command + ' ' + path.basename(file), 'okayscript',
        new vscode.ProcessExecution(okayscriptPath(), args, { cwd: path.dirname(file) }), ['$okayscript']);
    task.presentationOptions = { reveal: vscode.TaskRevealKind.Always, clear: true };
    if (command === 'build') task.group = vscode.TaskGroup.Build;
    await vscode.tasks.executeTask(task);
}

// ---- Start and stop

function startClient(context) {
    if (!vscode.workspace.getConfiguration('okayscript').get('languageServer')) return;
    client = new Client(okayscriptPath());
    client.start().catch((e) => output.appendLine('okayscript lsp did not start: ' + e.message));
}

function activate(context) {
    output = vscode.window.createOutputChannel('OkayScript');
    context.subscriptions.push(output);
    startClient(context);
    const selector = { language: 'okayscript' };
    context.subscriptions.push(
        vscode.workspace.onDidOpenTextDocument((doc) => client && client.ready && client.didOpen(doc)),
        vscode.workspace.onDidChangeTextDocument((e) => client && client.ready && client.didChange(e.document, e.contentChanges)),
        vscode.workspace.onDidCloseTextDocument((doc) => client && client.ready && client.didClose(doc)),
        vscode.languages.registerHoverProvider(selector, {
            async provideHover(doc, position) {
                const r = client && await client.at('textDocument/hover', doc, position);
                if (!r || !r.contents) return null;
                const value = typeof r.contents === 'string' ? r.contents : r.contents.value;
                return new vscode.Hover(new vscode.MarkdownString(value), r.range ? toRange(r.range) : undefined);
            }
        }),
        vscode.languages.registerDefinitionProvider(selector, {
            async provideDefinition(doc, position) {
                const r = client && await client.at('textDocument/definition', doc, position);
                if (!r) return null;
                const list = Array.isArray(r) ? r : [r];
                return list.map((l) => new vscode.Location(vscode.Uri.parse(l.uri), toRange(l.range)));
            }
        }),
        vscode.languages.registerCompletionItemProvider(selector, {
            async provideCompletionItems(doc, position) {
                const r = client && await client.at('textDocument/completion', doc, position);
                if (!r) return [];
                const items = Array.isArray(r) ? r : r.items || [];
                return items.map((i) => {
                    const item = new vscode.CompletionItem(i.label, typeof i.kind === 'number' ? i.kind - 1 : undefined);
                    if (i.detail) item.detail = i.detail;
                    return item;
                });
            }
        }, '.'),
        vscode.languages.registerDocumentSymbolProvider(selector, {
            async provideDocumentSymbols(doc) {
                if (!client || !client.ready || !client.proc) return [];
                await client.ready;
                try {
                    const r = await client.request('textDocument/documentSymbol', { textDocument: { uri: doc.uri.toString() } });
                    return (r || []).map(toSymbol);
                } catch (e) {
                    return [];
                }
            }
        }),
        // Format Document (Shift+Alt+F): the server's `okayscript fmt` layout as one edit (stage 12)
        vscode.languages.registerDocumentFormattingEditProvider(selector, {
            async provideDocumentFormattingEdits(doc) {
                if (!client || !client.ready || !client.proc) return [];
                await client.ready;
                try {
                    const r = await client.request('textDocument/formatting', {
                        textDocument: { uri: doc.uri.toString() }, options: { tabSize: 4, insertSpaces: true } });
                    return (r || []).map((e) => vscode.TextEdit.replace(toRange(e.range), e.newText));
                } catch (e) {
                    vscode.window.showWarningMessage('OkayScript: ' + e.message);
                    return [];
                }
            }
        }),
        // Rename Symbol (F2): across the project's files; the server refuses a name that clashes (stage 12)
        vscode.languages.registerRenameProvider(selector, {
            async prepareRename(doc, position) {
                const r = client && await client.request('textDocument/prepareRename', {
                    textDocument: { uri: doc.uri.toString() }, position: { line: position.line, character: position.character } });
                if (!r) throw new Error('nothing to rename here');
                return { range: toRange(r.range), placeholder: r.placeholder };
            },
            async provideRenameEdits(doc, position, newName) {
                const r = client && await client.request('textDocument/rename', {
                    textDocument: { uri: doc.uri.toString() }, position: { line: position.line, character: position.character },
                    newName });
                const edit = new vscode.WorkspaceEdit();
                for (const uri of Object.keys((r && r.changes) || {}))
                    for (const e of r.changes[uri]) edit.replace(vscode.Uri.parse(uri), toRange(e.range), e.newText);
                return edit;
            }
        }),
        // Find All References (Shift+F12), the highlights of the name under the cursor, the parameter hints inside a
        // call, Go to Symbol in Workspace (Ctrl+T) and the quick fix of a "did you mean" (design note 117)
        vscode.languages.registerReferenceProvider(selector, {
            async provideReferences(doc, position, context) {
                if (!client || !client.ready || !client.proc) return [];
                await client.ready;
                try {
                    const r = await client.request('textDocument/references', {
                        textDocument: { uri: doc.uri.toString() }, position: { line: position.line, character: position.character },
                        context: { includeDeclaration: !!(context && context.includeDeclaration) } });
                    return (r || []).map((l) => new vscode.Location(vscode.Uri.parse(l.uri), toRange(l.range)));
                } catch (e) {
                    return [];
                }
            }
        }),
        vscode.languages.registerDocumentHighlightProvider(selector, {
            async provideDocumentHighlights(doc, position) {
                const r = client && await client.at('textDocument/documentHighlight', doc, position);
                return (r || []).map((h) => new vscode.DocumentHighlight(toRange(h.range)));
            }
        }),
        vscode.languages.registerSignatureHelpProvider(selector, {
            async provideSignatureHelp(doc, position) {
                const r = client && await client.at('textDocument/signatureHelp', doc, position);
                if (!r || !r.signatures || !r.signatures.length) return null;
                const help = new vscode.SignatureHelp();
                help.signatures = r.signatures.map((sg) => {
                    const info = new vscode.SignatureInformation(sg.label);
                    info.parameters = (sg.parameters || []).map((p) => new vscode.ParameterInformation(p.label));
                    return info;
                });
                help.activeSignature = r.activeSignature || 0;
                help.activeParameter = r.activeParameter || 0;
                return help;
            }
        }, '(', ','),
        vscode.languages.registerWorkspaceSymbolProvider({
            async provideWorkspaceSymbols(query) {
                if (!client || !client.ready || !client.proc) return [];
                await client.ready;
                try {
                    const r = await client.request('workspace/symbol', { query });
                    return (r || []).map((y) => new vscode.SymbolInformation(y.name, y.kind - 1, y.containerName || '',
                        new vscode.Location(vscode.Uri.parse(y.location.uri), toRange(y.location.range))));
                } catch (e) {
                    return [];
                }
            }
        }),
        vscode.languages.registerCodeActionsProvider(selector, {
            async provideCodeActions(doc, range) {
                if (!client || !client.ready || !client.proc) return [];
                await client.ready;
                try {
                    const r = await client.request('textDocument/codeAction', {
                        textDocument: { uri: doc.uri.toString() },
                        range: { start: { line: range.start.line, character: range.start.character },
                                 end: { line: range.end.line, character: range.end.character } },
                        context: { diagnostics: [] } });
                    return (r || []).map((a) => {
                        const action = new vscode.CodeAction(a.title, vscode.CodeActionKind.QuickFix);
                        const edit = new vscode.WorkspaceEdit();
                        for (const uri of Object.keys((a.edit && a.edit.changes) || {}))
                            for (const e of a.edit.changes[uri]) edit.replace(vscode.Uri.parse(uri), toRange(e.range), e.newText);
                        action.edit = edit;
                        action.isPreferred = !!a.isPreferred;
                        return action;
                    });
                } catch (e) {
                    return [];
                }
            }
        }, { providedCodeActionKinds: [vscode.CodeActionKind.QuickFix] }),
        // Step 13: colours by meaning (semantic tokens), the types of `var`s (inlay hints), folding, reference counts
        vscode.languages.registerDocumentSemanticTokensProvider(selector, {
            async provideDocumentSemanticTokens(doc) {
                const r = client && await client.whole('textDocument/semanticTokens/full', doc, null, null);
                const data = (r && r.data) || [];
                // the server's numbers go through its legend to ours (the same list today)
                const out = new Uint32Array(data.length);
                for (let i = 0; i + 4 < data.length; i += 5) {
                    out[i] = data[i];
                    out[i + 1] = data[i + 1];
                    out[i + 2] = data[i + 2];
                    const name = semanticLegend.types[data[i + 3]];
                    out[i + 3] = Math.max(0, kTokenTypes.indexOf(name));
                    let mods = 0;
                    semanticLegend.modifiers.forEach((m, b) => {
                        const at = kTokenModifiers.indexOf(m);
                        if ((data[i + 4] & (1 << b)) && at >= 0) mods |= 1 << at;
                    });
                    out[i + 4] = mods;
                }
                return new vscode.SemanticTokens(out);
            }
        }, new vscode.SemanticTokensLegend(kTokenTypes, kTokenModifiers)),
        vscode.languages.registerInlayHintsProvider(selector, {
            async provideInlayHints(doc, range) {
                const r = client && await client.whole('textDocument/inlayHint', doc, {
                    range: { start: { line: range.start.line, character: range.start.character },
                             end: { line: range.end.line, character: range.end.character } } }, []);
                return (r || []).map((h) => new vscode.InlayHint(new vscode.Position(h.position.line, h.position.character),
                    h.label, h.kind === 1 ? vscode.InlayHintKind.Type : vscode.InlayHintKind.Parameter));
            }
        }),
        vscode.languages.registerFoldingRangeProvider(selector, {
            async provideFoldingRanges(doc) {
                const r = client && await client.whole('textDocument/foldingRange', doc, null, []);
                const kinds = { comment: vscode.FoldingRangeKind.Comment, imports: vscode.FoldingRangeKind.Imports };
                return (r || []).map((f) => new vscode.FoldingRange(f.startLine, f.endLine, kinds[f.kind]));
            }
        }),
        vscode.languages.registerCodeLensProvider(selector, {
            async provideCodeLenses(doc) {
                const r = client && await client.whole('textDocument/codeLens', doc, null, []);
                return (r || []).map((l) => {
                    const lens = new vscode.CodeLens(toRange(l.range));
                    lens.okayLens = l;
                    return lens;
                });
            },
            async resolveCodeLens(lens) {
                let title = 'references';
                try {
                    const r = client && client.proc ? await client.request('codeLens/resolve', lens.okayLens) : null;
                    if (r && r.command) title = r.command.title;
                } catch (e) {
                    // keep the plain title
                }
                lens.command = { title, command: '' };
                return lens;
            }
        }),
        vscode.commands.registerCommand('okayscript.build', () => runCommand('build')),
        vscode.commands.registerCommand('okayscript.run', () => runCommand('run')),
        vscode.commands.registerCommand('okayscript.check', () => runCommand('check')),
        vscode.commands.registerCommand('okayscript.runScript', () => runCommand('script')),
        vscode.commands.registerCommand('okayscript.restartServer', async () => {
            if (client) await client.stop();
            startClient(context);
        }),
        vscode.workspace.onDidChangeConfiguration(async (e) => {
            if (e.affectsConfiguration('okayscript.path') || e.affectsConfiguration('okayscript.languageServer') ||
                e.affectsConfiguration('okayscript.fileKind')) {
                if (client) await client.stop();
                client = null;
                startClient(context);
            }
        })
    );
}

async function deactivate() {
    if (client) await client.stop();
}

module.exports = { activate, deactivate };
