#!/usr/bin/env node
// Zero-dependency Node ESM manifest generator for Mr. Vocal Studio Desktop Edition.
// Produces a JSON component manifest containing product version, build number,
// commit SHA, platform, architecture, signing status, artifact hashes, component
// file SHA-256 hashes, and licence file verification.
//
// Usage:
//   node tools/packaging/generate_mvs_manifest.mjs \
//     --output package/mvs-manifest-windows-x64.json \
//     --version 0.1.0 \
//     --build-number 42 \
//     --commit abc1234 \
//     --platform windows \
//     --arch x64 \
//     --signed false \
//     --artifact package/MrVocalStudio-Desktop-0.1.0-Windows-x64-Setup.exe \
//     --component "standalone|Mr. Vocal Studio Standalone App|%ProgramFiles%\\Danyel OZ\\Mr. Vocal Studio|stage/standalone" \
//     --component "vst3|Mr. Vocal Studio VST3 Plug-in (64-bit)|%CommonProgramFiles%\\VST3\\Mr. Vocal Studio.vst3|stage/vst3"

import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';

const REQUIRED_LICENCE_FILES = ['LICENSE.txt', 'THIRD_PARTY_NOTICES.md'];

function printHelp() {
  console.log([
    'Usage: generate_mvs_manifest.mjs [options]',
    '  --output <path>           Output JSON path (stdout if omitted)',
    '  --version <semver>        Product version (required)',
    '  --build-number <num>      CI build number (default: 0)',
    '  --commit <sha>            Git commit SHA (default: local)',
    '  --platform <name>         Target platform: windows | macos (required)',
    '  --arch <name>             Architecture: x64 | universal2 (required)',
    '  --signed <true|false>     Whether artefacts are code-signed (default: false)',
    '  --artifact <path>         Repeatable: installer/package artifact file to hash',
    '  --component <spec>        Repeatable: "id|name|installPath|sourcePath"',
    '  --allow-missing-licences  Do not fail if required licence files are absent',
    '  -h, --help                Show this help'
  ].join('\n'));
}

function parseArgs(argv) {
  const opts = {
    output: '',
    version: '',
    buildNumber: '0',
    commit: 'local',
    platform: '',
    arch: '',
    signed: false,
    allowMissingLicences: false,
    artifacts: [],
    components: []
  };

  for (let i = 0; i < argv.length; i += 1) {
    const arg = argv[i];
    if (arg === '-h' || arg === '--help') {
      printHelp();
      process.exit(0);
    } else if (arg === '--allow-missing-licences') {
      opts.allowMissingLicences = true;
    } else if (arg === '--output') {
      opts.output = argv[++i] || '';
    } else if (arg === '--version') {
      opts.version = argv[++i] || '';
    } else if (arg === '--build-number') {
      opts.buildNumber = argv[++i] || '0';
    } else if (arg === '--commit') {
      opts.commit = argv[++i] || 'local';
    } else if (arg === '--platform') {
      opts.platform = argv[++i] || '';
    } else if (arg === '--arch') {
      opts.arch = argv[++i] || '';
    } else if (arg === '--signed') {
      const val = (argv[++i] || 'false').toLowerCase();
      opts.signed = val === 'true' || val === '1' || val === 'yes';
    } else if (arg === '--artifact') {
      opts.artifacts.push(argv[++i] || '');
    } else if (arg === '--component') {
      opts.components.push(argv[++i] || '');
    } else {
      throw new Error(`Unknown argument: ${arg}`);
    }
  }

  if (!opts.version) throw new Error('Missing required option: --version');
  if (!opts.platform) throw new Error('Missing required option: --platform');
  if (!opts.arch) throw new Error('Missing required option: --arch');
  return opts;
}

function sha256File(filePath) {
  const hash = crypto.createHash('sha256');
  const data = fs.readFileSync(filePath);
  hash.update(data);
  return {
    sizeBytes: data.length,
    sha256: hash.digest('hex')
  };
}

function collectFiles(rootPath) {
  const stat = fs.statSync(rootPath);
  if (stat.isFile()) {
    const info = sha256File(rootPath);
    return [{
      path: path.basename(rootPath),
      sizeBytes: info.sizeBytes,
      sha256: info.sha256
    }];
  }

  const results = [];
  function walk(currentDir) {
    const entries = fs.readdirSync(currentDir, { withFileTypes: true });
    entries.sort((a, b) => a.name.localeCompare(b.name));
    for (const entry of entries) {
      const fullPath = path.join(currentDir, entry.name);
      if (entry.isSymbolicLink()) {
        continue;
      }
      if (entry.isDirectory()) {
        walk(fullPath);
      } else if (entry.isFile()) {
        const rel = path.relative(rootPath, fullPath).split(path.sep).join('/');
        const info = sha256File(fullPath);
        results.push({
          path: rel,
          sizeBytes: info.sizeBytes,
          sha256: info.sha256
        });
      }
    }
  }

  walk(rootPath);
  return results;
}

function verifyLicences(files) {
  const found = [];
  const missing = [];
  for (const req of REQUIRED_LICENCE_FILES) {
    const match = files.find((f) => {
      const base = path.posix.basename(f.path);
      return base === req && f.sizeBytes > 0;
    });
    if (match) {
      found.push(match.path);
    } else {
      missing.push(req);
    }
  }
  return {
    ok: missing.length === 0,
    found,
    missing
  };
}

function main() {
  const opts = parseArgs(process.argv.slice(2));

  const artifacts = opts.artifacts.map((artifactPath) => {
    if (!fs.existsSync(artifactPath)) {
      throw new Error(`Artifact file not found: ${artifactPath}`);
    }
    const info = sha256File(artifactPath);
    return {
      name: path.basename(artifactPath),
      sizeBytes: info.sizeBytes,
      sha256: info.sha256
    };
  });

  const components = opts.components.map((spec) => {
    const parts = spec.split('|');
    if (parts.length !== 4) {
      throw new Error(`Invalid --component spec (expected "id|name|installPath|sourcePath"): ${spec}`);
    }
    const [id, name, installPath, sourcePath] = parts;
    if (!fs.existsSync(sourcePath)) {
      throw new Error(`Component source path not found for "${id}": ${sourcePath}`);
    }
    const files = collectFiles(sourcePath);
    const totalBytes = files.reduce((sum, f) => sum + f.sizeBytes, 0);
    const licenceVerification = verifyLicences(files);
    return {
      id,
      name,
      installPath,
      fileCount: files.length,
      totalBytes,
      licenceVerification,
      files
    };
  });

  const allLicencesOk = components.every((c) => c.licenceVerification.ok);

  const manifest = {
    schemaVersion: '1.0',
    product: 'Mr. Vocal Studio Desktop Edition',
    publisher: 'Danyel OZ',
    version: opts.version,
    buildNumber: opts.buildNumber,
    commitSha: opts.commit,
    generatedAt: new Date().toISOString(),
    platform: opts.platform,
    architecture: opts.arch,
    signed: opts.signed,
    signingStatus: opts.signed ? 'signed' : 'UNSIGNED_QA',
    licenceVerification: {
      ok: allLicencesOk,
      requiredFiles: REQUIRED_LICENCE_FILES
    },
    artifacts,
    components
  };

  const json = `${JSON.stringify(manifest, null, 2)}\n`;
  if (opts.output) {
    fs.mkdirSync(path.dirname(path.resolve(opts.output)), { recursive: true });
    fs.writeFileSync(opts.output, json, 'utf8');
  } else {
    process.stdout.write(json);
  }

  if (!allLicencesOk && !opts.allowMissingLicences) {
    const failed = components
      .filter((c) => !c.licenceVerification.ok)
      .map((c) => `${c.id} (missing: ${c.licenceVerification.missing.join(', ')})`)
      .join('; ');
    throw new Error(`Licence verification failed for component(s): ${failed}`);
  }
}

try {
  main();
} catch (err) {
  console.error(`[mvs-manifest] ERROR: ${err.message}`);
  process.exit(1);
}
