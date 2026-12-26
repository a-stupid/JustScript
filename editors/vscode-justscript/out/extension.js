'use strict';

const vscode = require('vscode');
const cp = require('child_process');
const fs = require('fs');
const path = require('path');
const os = require('os');

let serverProc = null;
let nextId = 1;
const pending = new Map();
let readBuffer = Buffer.alloc(0);
let diagnosticCollection = null;
let outputChannel = null;

function isExecutable(p) {
  try {
    fs.accessSync(p, fs.constants.X_OK);
    return true;
  } catch {
    return false;
  }
}

function resolveServerPath() {
  const cfg = vscode.workspace.getConfiguration('justscript');
  const configured = (cfg.get('server.path') || '').trim();
  if (configured) return configured;

  const isWin = process.platform === 'win32';
  const binName = isWin ? 'just-ls.exe' : 'just-ls';

  // 1. Check workspace build/just-ls first (handy when developing JustScript)
  const folders = vscode.workspace.workspaceFolders || [];
  for (const f of folders) {
    const candidate = path.join(f.uri.fsPath, 'build', binName);
    if (isExecutable(candidate)) return candidate;
  }

  // 2. Check standard OS install locations (macOS Apple Silicon/Intel, Linux, user-local)
  const candidates = [
    path.join('/opt/homebrew/bin', binName),
    path.join('/usr/local/bin', binName),
    path.join(os.homedir(), '.local', 'bin', binName),
  ];
  for (const c of candidates) {
    if (isExecutable(c)) return c;
  }

  // 3. Fallback to PATH
  return binName;
}

function sendMessage(payload) {
  if (!serverProc || !serverProc.stdin || serverProc.killed) return;
  const json = JSON.stringify(payload);
  const body = Buffer.from(json, 'utf8');
  const header = Buffer.from(`Content-Length: ${body.length}\r\n\r\n`, 'ascii');
  serverProc.stdin.write(Buffer.concat([header, body]));
}

function sendRequest(method, params) {
  return new Promise((resolve) => {
    if (!serverProc || serverProc.killed) {
      resolve(null);
      return;
    }
    const id = nextId++;
    pending.set(id, resolve);
    sendMessage({ jsonrpc: '2.0', id, method, params });
  });
}

function sendNotification(method, params) {
  sendMessage({ jsonrpc: '2.0', method, params });
}

function handleServerMessage(msg) {
  if (typeof msg.id === 'number' && pending.has(msg.id)) {
    const resolve = pending.get(msg.id);
    pending.delete(msg.id);
    resolve(msg.result !== undefined ? msg.result : null);
    return;
  }

  if (msg.method === 'textDocument/publishDiagnostics' && msg.params && diagnosticCollection) {
    const uri = vscode.Uri.parse(msg.params.uri);
    const diags = (msg.params.diagnostics || []).map((d) => {
      const range = new vscode.Range(
        d.range.start.line,
        d.range.start.character,
        d.range.end.line,
        d.range.end.character
      );
      const sev = d.severity === 2
        ? vscode.DiagnosticSeverity.Warning
        : vscode.DiagnosticSeverity.Error;
      const diag = new vscode.Diagnostic(range, d.message, sev);
      diag.source = d.source || 'just-ls';
      return diag;
    });
    diagnosticCollection.set(uri, diags);
  }
}

function onServerData(chunk) {
  readBuffer = Buffer.concat([readBuffer, chunk]);
  while (true) {
    const headerEnd = readBuffer.indexOf('\r\n\r\n');
    if (headerEnd === -1) break;
    const headerText = readBuffer.slice(0, headerEnd).toString('ascii');
    const match = /Content-Length:\s*(\d+)/i.exec(headerText);
    if (!match) {
      readBuffer = readBuffer.slice(headerEnd + 4);
      continue;
    }
    const contentLength = parseInt(match[1], 10);
    const totalLength = headerEnd + 4 + contentLength;
    if (readBuffer.length < totalLength) break;

    const body = readBuffer.slice(headerEnd + 4, totalLength).toString('utf8');
    readBuffer = readBuffer.slice(totalLength);
    try {
      handleServerMessage(JSON.parse(body));
    } catch (err) {
      if (outputChannel) outputChannel.appendLine(`[just-ls] JSON parse error: ${err.message}`);
    }
  }
}

function mapCompletionKind(kind) {
  switch (kind) {
    case 2:  return vscode.CompletionItemKind.Method;
    case 3:  return vscode.CompletionItemKind.Function;
    case 5:  return vscode.CompletionItemKind.Field;
    case 13: return vscode.CompletionItemKind.Enum;
    default: return vscode.CompletionItemKind.Variable;
  }
}

async function startServer() {
  const serverPath = resolveServerPath();
  outputChannel.appendLine(`[just-ls] Starting: ${serverPath}`);

  serverProc = cp.spawn(serverPath, [], { stdio: ['pipe', 'pipe', 'pipe'] });
  serverProc.stdout.on('data', onServerData);
  serverProc.stderr.on('data', (d) => outputChannel.appendLine(`[just-ls stderr] ${d.toString()}`));
  serverProc.on('error', (err) => {
    outputChannel.appendLine(`[just-ls] Failed to start (${serverPath}): ${err.message}`);
    vscode.window.showWarningMessage(
      `JustScript: Could not start '${serverPath}'. Run 'make install' or set 'justscript.server.path'.`
    );
  });
  serverProc.on('exit', () => {
    for (const resolve of pending.values()) resolve(null);
    pending.clear();
  });

  const rootUri = vscode.workspace.workspaceFolders && vscode.workspace.workspaceFolders.length > 0
    ? vscode.workspace.workspaceFolders[0].uri.toString()
    : null;

  await sendRequest('initialize', {
    processId: process.pid,
    rootUri,
    capabilities: {},
  });
  sendNotification('initialized', {});

  for (const doc of vscode.workspace.textDocuments) {
    if (doc.languageId === 'justscript') {
      sendNotification('textDocument/didOpen', {
        textDocument: {
          uri: doc.uri.toString(),
          languageId: 'justscript',
          version: doc.version,
          text: doc.getText(),
        },
      });
    }
  }
}

function activate(context) {
  outputChannel = vscode.window.createOutputChannel('JustScript');
  diagnosticCollection = vscode.languages.createDiagnosticCollection('justscript');
  context.subscriptions.push(outputChannel, diagnosticCollection);

  startServer();

  context.subscriptions.push(
    vscode.workspace.onDidOpenTextDocument((doc) => {
      if (doc.languageId !== 'justscript') return;
      sendNotification('textDocument/didOpen', {
        textDocument: {
          uri: doc.uri.toString(),
          languageId: 'justscript',
          version: doc.version,
          text: doc.getText(),
        },
      });
    }),
    vscode.workspace.onDidChangeTextDocument((ev) => {
      if (ev.document.languageId !== 'justscript') return;
      sendNotification('textDocument/didChange', {
        textDocument: {
          uri: ev.document.uri.toString(),
          version: ev.document.version,
        },
        contentChanges: [{ text: ev.document.getText() }],
      });
    }),
    vscode.workspace.onDidCloseTextDocument((doc) => {
      if (doc.languageId !== 'justscript') return;
      diagnosticCollection.delete(doc.uri);
    }),
    vscode.languages.registerHoverProvider('justscript', {
      async provideHover(doc, pos) {
        const res = await sendRequest('textDocument/hover', {
          textDocument: { uri: doc.uri.toString() },
          position: { line: pos.line, character: pos.character },
        });
        if (!res || !res.contents) return null;
        const val = typeof res.contents === 'string' ? res.contents : res.contents.value;
        return new vscode.Hover(new vscode.MarkdownString(val));
      },
    }),
    vscode.languages.registerDefinitionProvider('justscript', {
      async provideDefinition(doc, pos) {
        const res = await sendRequest('textDocument/definition', {
          textDocument: { uri: doc.uri.toString() },
          position: { line: pos.line, character: pos.character },
        });
        if (!res || !res.uri || !res.range) return null;
        return new vscode.Location(
          vscode.Uri.parse(res.uri),
          new vscode.Position(res.range.start.line, res.range.start.character)
        );
      },
    }),
    vscode.languages.registerCompletionItemProvider(
      'justscript',
      {
        async provideCompletionItems(doc, pos) {
          const res = await sendRequest('textDocument/completion', {
            textDocument: { uri: doc.uri.toString() },
            position: { line: pos.line, character: pos.character },
          });
          if (!Array.isArray(res)) return [];
          return res.map((item) => {
            const ci = new vscode.CompletionItem(item.label, mapCompletionKind(item.kind));
            if (item.detail) ci.detail = item.detail;
            return ci;
          });
        },
      },
      '.',
      ':'
    )
  );
}

async function deactivate() {
  if (serverProc && !serverProc.killed) {
    try {
      await sendRequest('shutdown', null);
      sendNotification('exit', null);
    } catch {
      // ignore
    }
    serverProc.kill();
    serverProc = null;
  }
}

module.exports = { activate, deactivate };
