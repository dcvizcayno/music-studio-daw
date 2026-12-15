#!/usr/bin/env node
// Reviewable release version proposal calculator (FIX-01 / ADR-0169).
// Reads CMakeLists.txt VERSION, compares with the latest approved vX.Y.Z tag,
// classifies commits since that tag using Conventional Commits, and outputs a
// deterministic proposal + draft release notes without mutating tags or publishing.

import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';

const SEMVER_RE = /^(\d+)\.(\d+)\.(\d+)$/;

export function parseSemver(v) {
  const m = String(v || '').trim().replace(/^v/, '').match(SEMVER_RE);
  if (!m) return null;
  return { major: Number(m[1]), minor: Number(m[2]), patch: Number(m[3]) };
}

export function formatSemver(s) {
  return `${s.major}.${s.minor}.${s.patch}`;
}

export function readCmakeVersion(cmakePath) {
  const text = fs.readFileSync(cmakePath, 'utf8');
  const m = text.match(/project\s*\([^)]*?\bVERSION\s+(\d+\.\d+\.\d+)/s);
  if (!m) throw new Error(`Could not find project(... VERSION X.Y.Z) in ${cmakePath}`);
  return m[1];
}

export function updateCmakeVersionText(text, newVersion) {
  if (!parseSemver(newVersion)) throw new Error(`Invalid semantic version: ${newVersion}`);
  let replaced = false;
  const updated = text.replace(/(project\s*\([^)]*?\bVERSION\s+)(\d+\.\d+\.\d+)/s, (_, prefix) => {
    replaced = true;
    return `${prefix}${newVersion}`;
  });
  if (!replaced) throw new Error('Could not locate project(... VERSION X.Y.Z) to update');
  return updated;
}

const COMMIT_HEADER_RE = /^([a-zA-Z]+)(?:\(([^)]+)\))?(!)?:\s+(.+)$/;
const NO_BUMP_TYPES = new Set(['docs', 'ci', 'chore', 'test', 'tests', 'style', 'build', 'refactor', 'perf']);

export function classifyCommit(commit) {
  const subject = String(commit.subject || '').trim();
  const body = String(commit.body || '');
  const labels = Array.isArray(commit.labels) ? commit.labels.map(l => String(l).toLowerCase()) : [];

  const isBreakingLabel = labels.includes('breaking') || labels.includes('release:major');
  const isMinorLabel = labels.includes('feature') || labels.includes('enhancement') || labels.includes('release:minor');
  const isPatchLabel = labels.includes('bug') || labels.includes('fix') || labels.includes('release:patch');

  const m = subject.match(COMMIT_HEADER_RE);
  const type = m ? m[1].toLowerCase() : null;
  const bang = Boolean(m && m[3] === '!');
  const bodyBreaking = /(?:^|\n)BREAKING[ -]CHANGE:/i.test(body);

  if (bang || bodyBreaking || isBreakingLabel) {
    return { kind: 'breaking', type: type || 'breaking', subject };
  }
  if (type === 'feat' || isMinorLabel) {
    return { kind: 'minor', type: type || 'feat', subject };
  }
  if (type === 'fix' || isPatchLabel) {
    return { kind: 'patch', type: type || 'fix', subject };
  }
  if (type && NO_BUMP_TYPES.has(type)) {
    return { kind: 'none', type, subject };
  }
  return { kind: 'unclassified', type: type || 'unknown', subject };
}

export function proposeRelease({ cmakeVersion, latestTag = null, commits = [], existingProposalVersion = null }) {
  const base = parseSemver(cmakeVersion);
  if (!base) {
    return {
      ok: false,
      error: `Invalid CMakeLists.txt version "${cmakeVersion}"`,
      discrepancy: true,
    };
  }

  if (latestTag) {
    const tagSemver = parseSemver(latestTag);
    if (!tagSemver) {
      return {
        ok: false,
        error: `Latest version tag "${latestTag}" is not a valid vX.Y.Z semantic tag`,
        discrepancy: true,
      };
    }
    if (formatSemver(tagSemver) !== formatSemver(base)) {
      return {
        ok: false,
        error: `Source and tag history disagree: CMakeLists.txt has ${formatSemver(base)} while latest approved tag is ${latestTag}`,
        discrepancy: true,
        cmakeVersion: formatSemver(base),
        latestTag,
      };
    }
  }

  const breaking = [];
  const features = [];
  const fixes = [];
  const maintenance = [];
  const unclassified = [];

  for (const c of commits) {
    const cls = classifyCommit(c);
    if (cls.kind === 'breaking') breaking.push(cls);
    else if (cls.kind === 'minor') features.push(cls);
    else if (cls.kind === 'patch') fixes.push(cls);
    else if (cls.kind === 'none') maintenance.push(cls);
    else unclassified.push(cls);
  }

  let bump = 'none';
  let requiresReleaseDecision = false;
  let proposed = { ...base };

  if (breaking.length > 0) {
    bump = base.major === 0 ? 'breaking_pre_1_0' : 'major';
    requiresReleaseDecision = true;
    // Before 1.0, never auto-promote to 1.0.0 without an explicit release decision; keep proposed minor candidate flagged.
    if (base.major === 0) {
      proposed = { major: base.major, minor: base.minor + 1, patch: 0 };
    } else {
      proposed = { major: base.major + 1, minor: 0, patch: 0 };
    }
  } else if (features.length > 0) {
    bump = 'minor';
    proposed = { major: base.major, minor: base.minor + 1, patch: 0 };
  } else if (fixes.length > 0) {
    bump = 'patch';
    proposed = { major: base.major, minor: base.minor, patch: base.patch + 1 };
  }

  const proposedVersion = formatSemver(proposed);
  const unchanged = proposedVersion === formatSemver(base);
  const alreadyProposed = existingProposalVersion === proposedVersion;

  const lines = [];
  lines.push(`# Draft release notes · Mr Music Studio v${proposedVersion}`);
  lines.push('');
  lines.push(`- **Baseline version:** \`${formatSemver(base)}\`${latestTag ? ` (tag \`${latestTag}\`)` : ' (from `CMakeLists.txt`; no prior `vX.Y.Z` tag)'}`);
  lines.push(`- **Proposed bump:** \`${bump}\`${unchanged ? ' (no version bump required)' : ` -> \`${proposedVersion}\``}`);
  if (requiresReleaseDecision) {
    lines.push('- **Action required:** Breaking change detected. Explicit maintainer release decision is required before bumping.');
  }
  if (unclassified.length > 0) {
    lines.push(`- **Review required:** ${unclassified.length} unclassified commit(s) need human triage.`);
  }
  if (breaking.length > 0) {
    lines.push('', '## Breaking changes (requires release decision)');
    for (const c of breaking) lines.push(`- ${c.subject}`);
  }
  if (features.length > 0) {
    lines.push('', '## New features');
    for (const c of features) lines.push(`- ${c.subject}`);
  }
  if (fixes.length > 0) {
    lines.push('', '## Fixes');
    for (const c of fixes) lines.push(`- ${c.subject}`);
  }
  if (unclassified.length > 0) {
    lines.push('', '## Unclassified (needs review)');
    for (const c of unclassified) lines.push(`- ${c.subject}`);
  }
  if (maintenance.length > 0) {
    lines.push('', '## Documentation, CI and maintenance');
    for (const c of maintenance) lines.push(`- ${c.subject}`);
  }

  return {
    ok: true,
    discrepancy: false,
    baselineVersion: formatSemver(base),
    latestTag,
    bump,
    proposedVersion,
    unchanged,
    alreadyProposed,
    requiresReleaseDecision,
    needsReview: requiresReleaseDecision || unclassified.length > 0,
    counts: {
      breaking: breaking.length,
      features: features.length,
      fixes: fixes.length,
      maintenance: maintenance.length,
      unclassified: unclassified.length,
    },
    unclassified: unclassified.map(c => c.subject),
    draftNotes: `${lines.join('\n')}\n`,
  };
}

export function verifyTagMatchesCmake(tag, cmakeVersion) {
  const tagSemver = parseSemver(tag);
  const cmakeSemver = parseSemver(cmakeVersion);
  if (!tagSemver || !cmakeSemver) {
    return { ok: false, error: `Invalid version comparison: tag="${tag}", CMakeLists.txt="${cmakeVersion}"` };
  }
  const expected = `v${formatSemver(cmakeSemver)}`;
  if (tag !== expected) {
    return { ok: false, error: `Tag "${tag}" disagrees with CMakeLists.txt VERSION ${formatSemver(cmakeSemver)} (expected ${expected})` };
  }
  return { ok: true, tag, version: formatSemver(cmakeSemver) };
}

function runGit(repoDir, args) {
  return execFileSync('git', args, { cwd: repoDir, encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] }).trim();
}

function getLatestVersionTag(repoDir) {
  try {
    const out = runGit(repoDir, ['tag', '--list', 'v[0-9]*.[0-9]*.[0-9]*', '--sort=-v:refname']);
    const tags = out.split(/\r?\n/).map(s => s.trim()).filter(s => /^v\d+\.\d+\.\d+$/.test(s));
    return tags[0] || null;
  } catch {
    return null;
  }
}

function getCommitsSince(repoDir, tag) {
  const range = tag ? `${tag}..HEAD` : 'HEAD';
  const raw = runGit(repoDir, ['log', range, '--format=%s%x1f%b%x1e']);
  if (!raw) return [];
  return raw
    .split('\x1e')
    .map(r => r.trim())
    .filter(Boolean)
    .map(entry => {
      const [subject, body = ''] = entry.split('\x1f');
      return { subject: (subject || '').trim(), body: body.trim() };
    });
}

function main(argv) {
  const args = new Set(argv);
  const getVal = flag => {
    const i = argv.indexOf(flag);
    return i >= 0 && i + 1 < argv.length ? argv[i + 1] : null;
  };
  const repoDir = path.resolve(getVal('--repo') || process.cwd());
  const cmakePath = path.join(repoDir, 'CMakeLists.txt');
  const cmakeVersion = readCmakeVersion(cmakePath);

  const checkTag = getVal('--check-tag');
  if (checkTag !== null) {
    const res = verifyTagMatchesCmake(checkTag, cmakeVersion);
    if (args.has('--json')) console.log(JSON.stringify(res, null, 2));
    else console.log(res.ok ? `OK: ${checkTag} matches CMakeLists.txt ${cmakeVersion}` : `ERROR: ${res.error}`);
    process.exit(res.ok ? 0 : 1);
  }

  const latestTag = getLatestVersionTag(repoDir);
  const commits = getCommitsSince(repoDir, latestTag);
  const proposal = proposeRelease({ cmakeVersion, latestTag, commits });

  if (args.has('--apply') && proposal.ok && !proposal.unchanged && !proposal.requiresReleaseDecision) {
    const currentText = fs.readFileSync(cmakePath, 'utf8');
    fs.writeFileSync(cmakePath, updateCmakeVersionText(currentText, proposal.proposedVersion), 'utf8');
  }

  if (args.has('--json')) {
    console.log(JSON.stringify(proposal, null, 2));
  } else if (!proposal.ok) {
    console.error(`ERROR: ${proposal.error}`);
  } else {
    console.log(proposal.draftNotes);
  }
  process.exit(proposal.ok ? 0 : 1);
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) {
  main(process.argv.slice(2));
}
