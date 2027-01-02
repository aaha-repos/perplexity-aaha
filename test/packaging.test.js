"use strict";
const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");

const packageJson = require("../package.json");
const sourceRoot = path.resolve(__dirname, "..");

test("distribution builds explicitly disable publishing", () => {
  const tokens = packageJson.scripts.dist.trim().split(/\s+/);
  const publishIndex = tokens.indexOf("--publish");
  assert.notEqual(publishIndex, -1);
  assert.equal(tokens[publishIndex + 1], "never");
});

test("CI uses the guarded build path and current action runtimes", () => {
  const buildScript = fs.readFileSync(path.join(sourceRoot, "build.sh"), "utf8");
  const workflow = fs.readFileSync(path.join(sourceRoot, ".github", "workflows", "ci.yml"), "utf8");
  assert.match(buildScript, /\bnpm run dist\b/);
  assert.match(workflow, /^\s*- uses: actions\/checkout@3d3c42e5aac5ba805825da76410c181273ba90b1 /m);
  assert.match(workflow, /\bnodejs24 nodejs24-npm nodejs24-npm-bin\b/);
  assert.match(workflow, /image: registry\.fedoraproject\.org\/fedora:45@sha256:[0-9a-f]{64}\s/);
  assert.match(workflow, /^\s+types: \[ready_for_review\]$/m);
  assert.match(workflow, /"\$EXPECTED" == "\$CANDIDATE"/);
  assert.match(workflow, /^\s+persist-credentials: false$/m);
  assert.match(workflow, /^\s+contents: read$/m);
  assert.doesNotMatch(workflow, /pull_request_target:|contents: write|secrets\./);
  assert.match(workflow, /^\s+npm audit --audit-level=high$/m);
  assert.match(workflow, /^\s+\.\/build\.sh$/m);
  assert.match(workflow, /^\s+packaging\/check-fedora\.sh$/m);
});

test("both Fedora jobs verify checkout identity as the non-root build user", () => {
  for (const file of ["ci.yml", "qt-preview.yml"]) {
    const job = fs.readFileSync(path.join(sourceRoot, ".github", "workflows", file), "utf8");
    const changeOwner = job.indexOf("chown -R ");
    const dropPrivileges = job.indexOf("runuser -u ");
    const verify = job.indexOf("git rev-parse HEAD");
    assert.ok(changeOwner > 0 && changeOwner < dropPrivileges && dropPrivileges < verify, file);
    assert.ok(verify < job.indexOf("packaging/check-fedora.sh"), file);
    assert.doesNotMatch(job, /safe\.directory|pull_request_target:|contents: write/);
    if (file === "ci.yml") {
      assert.match(job, /fetch-depth: 0/);
      assert.match(job, /git merge-base --is-ancestor "\$BASE_SHA" HEAD/);
      assert.ok(verify < job.indexOf("npm ci"));
    } else {
      assert.match(job, /refs\/heads\/master/);
      assert.match(job, /github\.ref_protected/);
    }
  }
});

test("release workflow is manual-only and reuses the guarded build", () => {
  const workflow = fs.readFileSync(path.join(sourceRoot, ".github", "workflows", "release.yml"), "utf8");
  const trigger = workflow.slice(workflow.indexOf("\non:"), workflow.indexOf("\npermissions:"));
  assert.match(trigger, /workflow_dispatch:/);
  assert.doesNotMatch(trigger, /\b(push|pull_request|release|schedule):/);
  assert.match(workflow, /^\s*- run: \.\/build\.sh$/m);
  assert.match(workflow, /--draft=false/);
});

test("builds start clean and install exactly one AppImage", () => {
  const buildScript = fs.readFileSync(path.join(sourceRoot, "build.sh"), "utf8");
  const installScript = fs.readFileSync(path.join(sourceRoot, "install.sh"), "utf8");
  assert.ok(buildScript.indexOf("rm -rf dist") !== -1);
  assert.ok(buildScript.indexOf("rm -rf dist") < buildScript.indexOf("npm run dist"));
  assert.match(buildScript, /expected exactly one AppImage/);
  assert.match(installScript, /expected exactly one AppImage/);
  assert.doesNotMatch(installScript, /cp dist\/\*\.AppImage/);
});
