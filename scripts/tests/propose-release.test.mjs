import assert from 'node:assert/strict';
import test from 'node:test';
import {
  proposeRelease,
  updateCmakeVersionText,
  verifyTagMatchesCmake,
} from '../propose-release.mjs';

test('propose-release: fixes only propose a single patch bump (0.1.0 -> 0.1.1)', () => {
  const res = proposeRelease({
    cmakeVersion: '0.1.0',
    latestTag: 'v0.1.0',
    commits: [
      { subject: 'fix(ui): clamp EffectPicker height (#161)' },
      { subject: 'fix(export): write standard WAV ICMT comment chunk' },
    ],
  });
  assert.equal(res.ok, true);
  assert.equal(res.bump, 'patch');
  assert.equal(res.proposedVersion, '0.1.1');
  assert.equal(res.requiresReleaseDecision, false);
  assert.equal(res.needsReview, false);
  assert.match(res.draftNotes, /Mr Music Studio v0\.1\.1/);
});

test('propose-release: new feature proposes a single minor bump (0.1.0 -> 0.2.0)', () => {
  const res = proposeRelease({
    cmakeVersion: '0.1.0',
    latestTag: 'v0.1.0',
    commits: [
      { subject: 'feat(assistant): reliable Co-Producer AI connections (#162)' },
    ],
  });
  assert.equal(res.ok, true);
  assert.equal(res.bump, 'minor');
  assert.equal(res.proposedVersion, '0.2.0');
  assert.equal(res.requiresReleaseDecision, false);
});

test('propose-release: mixed features and fixes apply the highest bump once', () => {
  const res = proposeRelease({
    cmakeVersion: '0.1.0',
    latestTag: null,
    commits: [
      { subject: 'feat(dsp): add Mr Vocal Rider' },
      { subject: 'feat(dsp): add Mr Granular' },
      { subject: 'fix(ui): fix Add Effect picker bounds' },
      { subject: 'docs: sync HANDOFF' },
    ],
  });
  assert.equal(res.ok, true);
  assert.equal(res.bump, 'minor');
  assert.equal(res.proposedVersion, '0.2.0');
  assert.equal(res.counts.features, 2);
  assert.equal(res.counts.fixes, 1);
  assert.equal(res.counts.maintenance, 1);
});

test('propose-release: breaking change before 1.0 requires explicit release decision', () => {
  const res = proposeRelease({
    cmakeVersion: '0.1.0',
    latestTag: 'v0.1.0',
    commits: [
      { subject: 'feat(songfile)!: drop legacy v0 project loader' },
    ],
  });
  assert.equal(res.ok, true);
  assert.equal(res.bump, 'breaking_pre_1_0');
  assert.equal(res.requiresReleaseDecision, true);
  assert.equal(res.needsReview, true);
  assert.notEqual(res.proposedVersion, '1.0.0');
});

test('propose-release: docs and CI-only changes keep the current version', () => {
  const res = proposeRelease({
    cmakeVersion: '0.1.0',
    latestTag: 'v0.1.0',
    commits: [
      { subject: 'docs: update LOCAL-MODELS guide' },
      { subject: 'ci: cache ccache cleanly' },
    ],
  });
  assert.equal(res.ok, true);
  assert.equal(res.bump, 'none');
  assert.equal(res.unchanged, true);
  assert.equal(res.proposedVersion, '0.1.0');
});

test('propose-release: unclassified commits are flagged for human review', () => {
  const res = proposeRelease({
    cmakeVersion: '0.1.0',
    latestTag: null,
    commits: [
      { subject: 'fix(app): fix window title' },
      { subject: 'WIP tweak export layout' },
    ],
  });
  assert.equal(res.ok, true);
  assert.equal(res.bump, 'patch');
  assert.equal(res.proposedVersion, '0.1.1');
  assert.equal(res.needsReview, true);
  assert.deepEqual(res.unclassified, ['WIP tweak export layout']);
});

test('propose-release: rerunning with the same inputs does not double-increment', () => {
  const commits = [{ subject: 'fix(app): preserve build label' }];
  const first = proposeRelease({ cmakeVersion: '0.1.0', latestTag: 'v0.1.0', commits });
  const second = proposeRelease({
    cmakeVersion: '0.1.0',
    latestTag: 'v0.1.0',
    commits,
    existingProposalVersion: first.proposedVersion,
  });
  assert.equal(first.proposedVersion, '0.1.1');
  assert.equal(second.proposedVersion, '0.1.1');
  assert.equal(second.alreadyProposed, true);
});

test('propose-release: source vs tag discrepancy fails explicitly before proceeding', () => {
  const res = proposeRelease({
    cmakeVersion: '0.2.0',
    latestTag: 'v0.1.0',
    commits: [{ subject: 'fix(app): something' }],
  });
  assert.equal(res.ok, false);
  assert.equal(res.discrepancy, true);
  assert.match(res.error, /disagree/i);
});

test('propose-release: tag verification rejects mismatching tag in dry run and accepts exact match', () => {
  const bad = verifyTagMatchesCmake('v0.2.0', '0.1.0');
  assert.equal(bad.ok, false);
  assert.match(bad.error, /disagrees/i);

  const ok = verifyTagMatchesCmake('v0.1.0', '0.1.0');
  assert.equal(ok.ok, true);
});

test('propose-release: updateCmakeVersionText updates project VERSION cleanly', () => {
  const before = 'project(MusicStudio\n    VERSION 0.1.0\n    DESCRIPTION "Mr Music Studio DAW")\n';
  const after = updateCmakeVersionText(before, '0.2.0');
  assert.match(after, /VERSION 0\.2\.0/);
  assert.doesNotMatch(after, /VERSION 0\.1\.0/);
});
