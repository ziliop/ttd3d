const assert = require('assert');
const {
  DEFAULT_BASE,
  resolveBaseBranch,
  buildDispatchInstructions,
  shouldSuppressDuplicate,
} = require('./grok-dispatch');

function test(name, fn) {
  try {
    fn();
    console.log('ok - ' + name);
  } catch (err) {
    console.error('FAIL - ' + name);
    console.error(err);
    process.exitCode = 1;
  }
}

test('default base when variable missing or blank', () => {
  assert.strictEqual(resolveBaseBranch({}), DEFAULT_BASE);
  assert.strictEqual(resolveBaseBranch({ GROK_BASE_BRANCH: '  ' }), DEFAULT_BASE);
  assert.strictEqual(resolveBaseBranch(null), DEFAULT_BASE);
});

test('configured base is used when set', () => {
  assert.strictEqual(resolveBaseBranch({ GROK_BASE_BRANCH: 'feature/custom-base' }), 'feature/custom-base');
  assert.strictEqual(resolveBaseBranch({ GROK_BASE_BRANCH: '  feature/trim  ' }), 'feature/trim');
});

test('dispatch instructions name exact branch and base', () => {
  const text = buildDispatchInstructions({
    issueNumber: 100,
    branchName: 'feature/issue-100-example',
    baseBranch: 'feature/native-multiplayer-hosting',
    baseSha: 'abc123def456',
    created: true,
  });
  assert.ok(text.includes('feature/issue-100-example'));
  assert.ok(text.includes('feature/native-multiplayer-hosting'));
  assert.ok(text.includes('abc123def456'.slice(0, 12)));
  assert.ok(text.includes('Closes #100'));
  assert.ok(!text.includes('targeting `main`'));
});

test('existing branch is reused (not reset)', () => {
  const text = buildDispatchInstructions({
    issueNumber: 42,
    branchName: 'feature/issue-42-work',
    baseBranch: DEFAULT_BASE,
    baseSha: 'deadbeef',
    created: false,
    existingSha: 'cafebabe1234',
  });
  assert.ok(text.includes('Reusing the existing branch'));
  assert.ok(text.includes('cafebabe1234'.slice(0, 12)));
  assert.ok(!text.includes('Created from'));
});

test('duplicate marker suppresses dispatch', () => {
  const marker = '<!-- grok-feature-dispatch -->';
  assert.strictEqual(shouldSuppressDuplicate([{ body: 'hello' }], marker), false);
  assert.strictEqual(shouldSuppressDuplicate([{ body: marker + '\n@Build' }], marker), true);
  assert.strictEqual(shouldSuppressDuplicate([], marker), false);
});

if (process.exitCode) {
  process.exit(process.exitCode);
}
console.log('all tests passed');
