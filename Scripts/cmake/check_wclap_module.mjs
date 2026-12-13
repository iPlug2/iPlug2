// Checks that a WCLAP's module.wasm has what a WCLAP host expects of it. See WCLAP.cmake.
//
//   node check_wclap_module.mjs <path to module.wasm>
//
// A WCLAP host instantiates the module itself, without the JavaScript that Emscripten would
// otherwise write for it, so anything that the module needs from that JavaScript is an error here
// rather than something to discover in a host.

import { readFileSync } from 'node:fs';

const path = process.argv[2];

if (!path) {
  console.error('usage: check_wclap_module.mjs <module.wasm>');
  process.exit(2);
}

const module = new WebAssembly.Module(readFileSync(path));
const moduleImports = WebAssembly.Module.imports(module);
const moduleExports = WebAssembly.Module.exports(module);
const errors = [];

// A host provides WASI, and nothing else
const foreignImports = moduleImports.filter(i => i.module !== 'wasi_snapshot_preview1');

if (foreignImports.length) {
  errors.push('imports that a WCLAP host does not provide:\n' + foreignImports.map(i => `    ${i.module}.${i.name} (${i.kind})`).join('\n')
    + '\n  The plug-in (or a library it uses) calls something that only exists in a web page, such as'
    + '\n  a timer, embind/EM_ASM, threads or C++ exception handling.');
}

const hasExport = (name, kind) => moduleExports.some(e => e.name === name && e.kind === kind);

if (!hasExport('clap_entry', 'global'))
  errors.push('no "clap_entry" export');

if (!hasExport('malloc', 'function'))
  errors.push('no "malloc" export');

if (!hasExport('memory', 'memory'))
  errors.push('no "memory" export');

const tables = moduleExports.filter(e => e.kind === 'table');

if (tables.length !== 1)
  errors.push(`${tables.length} function tables are exported, where a host expects one`);

if (!errors.length) {
  // Instantiating the module runs none of it: a host calls _initialize() and then uses clap_entry
  const stubs = {};

  for (const i of moduleImports) {
    stubs[i.module] ??= {};
    stubs[i.module][i.name] = () => { throw new Error(`${i.module}.${i.name} called`); };
  }

  const instance = new WebAssembly.Instance(module, stubs);
  const table = instance.exports[tables[0].name];

  // A host finds the function table by looking for one that ends with a function...
  if (!table.length || typeof table.get(table.length - 1) !== 'function')
    errors.push('the function table does not end with a function');

  // ...and adds its own functions to the end of it
  try {
    table.grow(1);
  } catch (e) {
    errors.push('the function table cannot grow (link with -sALLOW_TABLE_GROWTH=1)');
  }

  if (!Number(instance.exports.clap_entry.value))
    errors.push('"clap_entry" is null');
}

if (errors.length) {
  console.error(`${path} is not a valid WCLAP module:`);
  errors.forEach(e => console.error(`  ${e}`));
  process.exit(1);
}
