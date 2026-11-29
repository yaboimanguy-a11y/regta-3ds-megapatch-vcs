// Run a WASI (wasm32-wasip1) program with Node's built-in WASI.
// usage: node runwasi.mjs prog.wasm [args...]   (cwd and /data, /out are preopened)
import { readFile } from 'node:fs/promises';
import { WASI } from 'node:wasi';
import { argv, env, exit, cwd } from 'node:process';
const [, , wasmPath, ...args] = argv;
const preopens = { '.': cwd() };
if (env.WASI_DATA) preopens['/data'] = env.WASI_DATA;
if (env.WASI_OUT) preopens['/out'] = env.WASI_OUT;
// Only VCS* variables (tool switches such as VCSWORLD_TRACE) reach the program.
const wasiEnv = Object.fromEntries(Object.entries(env).filter(([k]) => k.startsWith('VCS')));
const wasi = new WASI({ version: 'preview1', args: [wasmPath, ...args], env: wasiEnv, preopens, returnOnExit: true });
const mod = await WebAssembly.compile(await readFile(wasmPath));
const inst = await WebAssembly.instantiate(mod, wasi.getImportObject());
exit(wasi.start(inst) ?? 0);
