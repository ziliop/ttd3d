const assert = require('assert');
const { dispatchGrokFeature, DEFAULT_BASE, MARKER } = require('./grok-dispatch');

function makeMocks(overrides = {}) {
  const calls = {
    getRef: [],
    createRef: [],
    listComments: [],
    createComment: [],
    setFailed: [],
    info: [],
  };
  const refs = overrides.refs || {};
  const comments = overrides.comments || [];
  const github = {
    rest: {
      git: {
        getRef: async ({ ref }) => {
          calls.getRef.push(ref);
          if (refs[ref]) return { data: { object: { sha: refs[ref] } } };
          const err = new Error('Not Found');
          err.status = 404;
          throw err;
        },
        createRef: async (args) => {
          calls.createRef.push(args);
          return { data: {} };
        },
      },
    },
    paginate: async (fn, args) => {
      calls.listComments.push(args);
      return comments;
    },
  };
  github.rest.issues = {
    listComments: async () => comments,
    createComment: async (args) => {
      calls.createComment.push(args);
      return { data: {} };
    },
  };
  const core = {
    setFailed: (msg) => calls.setFailed.push(msg),
    info: (msg) => calls.info.push(msg),
  };
  const context = {
    repo: { owner: 'ziliop', repo: 'ttd3d' },
    issue: { number: overrides.issueNumber || 100 },
    payload: { issue: { title: overrides.title || '[Feature] Example work' } },
  };
  const env = { GROK_BASE_BRANCH: overrides.baseVar };
  return { github, core, context, env, calls };
}

async function test(name, fn) {
  try {
    await fn();
    console.log('ok - ' + name);
  } catch (err) {
    console.error('FAIL - ' + name);
    console.error(err);
    process.exitCode = 1;
  }
}

(async () => {
  await test('duplicate marker: no branch create, no comment', async () => {
    const m = makeMocks({
      comments: [{ body: MARKER + '\nalready done' }],
      refs: { 'heads/feature/native-multiplayer-hosting': 'abc123' },
    });
    const result = await dispatchGrokFeature(m);
    assert.strictEqual(result.reason, 'duplicate');
    assert.strictEqual(m.calls.createRef.length, 0);
    assert.strictEqual(m.calls.createComment.length, 0);
  });

  await test('missing configured base: clear failure, no create/comment', async () => {
    const m = makeMocks({ baseVar: 'feature/does-not-exist' });
    const result = await dispatchGrokFeature(m);
    assert.strictEqual(result.ok, false);
    assert.strictEqual(result.reason, 'base-unresolved');
    assert.ok(m.calls.setFailed.length === 1);
    assert.ok(m.calls.setFailed[0].includes('could not be resolved'));
    assert.ok(m.calls.setFailed[0].includes('will not fall back to main'));
    assert.strictEqual(m.calls.createRef.length, 0);
    assert.strictEqual(m.calls.createComment.length, 0);
  });

  await test('new branch uses current base SHA', async () => {
    const baseSha = 'deadbeefcafebabe';
    const m = makeMocks({
      refs: { 'heads/feature/native-multiplayer-hosting': baseSha },
    });
    const result = await dispatchGrokFeature(m);
    assert.strictEqual(result.ok, true);
    assert.strictEqual(result.reason, 'created');
    assert.strictEqual(m.calls.createRef.length, 1);
    assert.strictEqual(m.calls.createRef[0].sha, baseSha);
    assert.ok(m.calls.createRef[0].ref.startsWith('refs/heads/feature/issue-100-'));
    assert.strictEqual(m.calls.createComment.length, 1);
    const body = m.calls.createComment[0].body;
    assert.ok(body.includes('\n'));
    assert.ok(!body.includes('\\n'));
    assert.ok(body.includes(MARKER));
    assert.ok(body.includes('@grok'));
    assert.ok(body.includes('@Build'));
    assert.ok(body.includes(DEFAULT_BASE));
    assert.ok(body.includes(baseSha.slice(0, 12)));
    assert.ok(body.includes('feature/issue-100-'));
  });

  await test('existing branch is never updated or reset', async () => {
    const existingSha = 'cafebabe12345678';
    const m = makeMocks({
      refs: {
        'heads/feature/native-multiplayer-hosting': 'newbase000000',
        'heads/feature/issue-100-example-work': existingSha,
      },
      title: '[Feature] Example work',
    });
    const result = await dispatchGrokFeature(m);
    assert.strictEqual(result.reason, 'reused');
    assert.strictEqual(m.calls.createRef.length, 0);
    assert.strictEqual(m.calls.createComment.length, 1);
    assert.ok(m.calls.createComment[0].body.includes(existingSha.slice(0, 12)));
    assert.ok(m.calls.createComment[0].body.includes('Reusing the existing branch'));
  });

  await test('configured base is used when set', async () => {
    const m = makeMocks({
      baseVar: 'feature/custom-base',
      refs: { 'heads/feature/custom-base': 'customsha0000' },
    });
    const result = await dispatchGrokFeature(m);
    assert.strictEqual(result.baseBranch, 'feature/custom-base');
    assert.strictEqual(m.calls.createRef[0].sha, 'customsha0000');
  });

  if (process.exitCode) process.exit(process.exitCode);
  console.log('all tests passed');
})();
