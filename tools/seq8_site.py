#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""SEQ-8's install page, with every build to choose from (the choice of a build after Melodee's web installer):
fm1-base's installer (base/web/installer.html) with a list in front of it, read from firmware/builds.json.

  tools/seq8_site.py SITE/seq8 PKG.fwsc VERSION COMMIT [NOTE]     the package added, the page made again
  tools/seq8_site.py SITE/seq8                                    the page alone

SITE is the gh-pages branch checked out: only its seq8/ folder is written. The newest KEEP builds stay."""
import datetime
import hashlib
import json
import re
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "base" / "tools"))
import make_site as ms  # noqa: E402
from build import read_conf  # noqa: E402

KEEP = 20
LOOM_BACKUP = "https://charlesvestal.github.io/fm1-loom/backup/"

PICKER = '''  <p><label for="build"><strong>Build</strong></label><br>
    <select id="build" disabled><option>Loading the builds…</option></select></p>
  <p class="small" id="buildinfo"></p>
'''
LOAD = '''/* the builds (tools/seq8_site.py): the newest first, ?build=X.Y.Z picks another */
let builds = [], turn = 0;
async function pick(v) {
  const mine = ++turn, b = builds.find((x) => x.version === v) || builds[0];
  image = null;
  $("go").disabled = true;
  $("bar").value = 0;
  meta.version = b.version; meta.product = b.product; meta.pkg = "firmware/" + b.pkg;
  $("build").value = b.version;
  $("buildinfo").replaceChildren(`${b.date} · ${b.note || ""} · `);
  const a = document.createElement("a");
  a.href = `{{REPO}}/commit/${b.commit}`; a.textContent = b.commit.slice(0, 7); a.target = "_blank"; a.rel = "noopener";
  const d = document.createElement("a");
  d.href = meta.pkg; d.download = b.pkg; d.textContent = "download the file";
  $("buildinfo").append(a, " · ", d);
  try {
    const r = await fetch(meta.pkg);
    if (!r.ok) throw new Error(`${meta.pkg}: HTTP ${r.status}`);
    const pkg = new Uint8Array(await r.arrayBuffer());
    const hex = [...new Uint8Array(await crypto.subtle.digest("SHA-256", pkg))].map((x) => x.toString(16).padStart(2, "0")).join("");
    if (mine !== turn) return;                    /* (another build picked meanwhile) */
    if (hex !== b.sha256 || productOf(pkg) !== b.product) { sayK("badpkg"); return; }
    const img = logicalImage(pkg);
    try { checkUfw(img); } catch (_) { sayK("badpkg"); return; }
    image = img;
    if (!navigator.requestMIDIAccess) { sayK("nomidi"); return; }
    say(`{{NAME}} ${b.version} is ready to install.`);
    $("go").disabled = writing;
  } catch (e) { if (mine === turn) sayK("loadfail", e.message); }
}
$("build").addEventListener("change", () => { if (!writing) pick($("build").value); });

(async () => {
  try {
    const r = await fetch("firmware/builds.json", { cache: "no-cache" });
    if (!r.ok) throw new Error(`builds.json: HTTP ${r.status}`);
    builds = await r.json();
    $("build").replaceChildren(...builds.map((b, i) => new Option(`${b.version}${i ? "" : " (latest)"} · ${b.date}`, b.version)));
    $("build").disabled = false;
    await pick(new URLSearchParams(location.search).get("build"));
  } catch (e) { sayK("loadfail", e.message); }
'''


def sub(html, old, new):
    if html.count(old) != 1:
        raise SystemExit(f"base/web/installer.html changed: {old[:60]!r} is there {html.count(old)} times")
    return html.replace(old, new)


def make_page(out, conf):
    html = (ROOT / "base/web/installer.html").read_text(encoding="utf-8")
    boot = ROOT / "base/web/m-bootloader" / f"fm1-uboot-{ms.MBOOT_VERSION}.fwsc"
    boot_name = f"m-bootloader-{ms.MBOOT_VERSION}.fwsc"
    shutil.copy(boot, out / "firmware" / boot_name)
    shutil.copy(boot.parent / "LICENSE", out / "firmware" / "m-bootloader-LICENSE.txt")
    html = sub(html, "  <h1>Install {{NAME}}</h1>\n", "  <h1>Install {{NAME}}</h1>\n" + PICKER)
    html = sub(html, '<button type="button" class="lang" id="lang"', '<button type="button" class="lang" id="lang" hidden')   # (the list is English alone)
    a = html.index("(async () => {\n  if (!navigator.requestMIDIAccess)")
    b = html.index("  /* m-bootloader: offered only when", a)
    html = html[:a] + LOAD + html[b:]
    html = sub(html, "$(\"go\").disabled = $(\"stockgo\").disabled = true;", "$(\"go\").disabled = $(\"stockgo\").disabled = $(\"build\").disabled = true;")
    html = sub(html, "  writing = false;\n", "  writing = false;\n  $(\"build\").disabled = false;\n")
    html = html.replace('href="../backup/"', 'href="backup/"')
    html = sub(html, '  <p class="backup"><strong data-t="bakh">Back up first.</strong> <span data-t="confirmbak"></span>\n    <a',
               '  <p class="backup"><strong>Coming from LOOM-8?</strong> SEQ-8 cannot read its projects, and saving in SEQ-8 replaces the '
               f'LOOM-8 project in that slot. <a href="{LOOM_BACKUP}" target="_blank" rel="noopener">Back up LOOM-8 first</a>.</p>\n'
               '  <p class="backup"><strong data-t="bakh">Back up first.</strong> <span data-t="confirmbak"></span>\n    <a')
    html = sub(html, '<a href="../" data-t="manual">Back to {{NAME}}</a>', f'<a href="{conf["repo"]}/blob/sequencer/docs/SEQ-8.md">The SEQ-8 guide</a>')
    lib = "\n".join(ms.strip_module((ROOT / "base/web" / f).read_text(encoding="utf-8")) for f in ("fm1ports.js", "fm1pkg.js", "fm1ota.js"))
    # (no separate resources: the package carries them, its loader writes them)
    meta = json.dumps({"version": "", "product": "", "pkg": "", "backup": True, "res": None,
                       "boot": {"pkg": "firmware/" + boot_name, "version": ms.MBOOT_VERSION,
                                "sha256": hashlib.sha256(boot.read_bytes()).hexdigest()}})
    for key, val in (("RES", conf["resources_what"]), ("RES_JA", conf["resources_what_ja"]), ("NAME", "SEQ-8"), ("REPO", conf["repo"]),
                     ("REPO_SHORT", conf["repo"].split("://")[1]), ("LICENSE", conf["licence"]), ("CREDITS", " " + conf["credits"])):
        html = html.replace("{{" + key + "}}", val)
    html = html.replace("/*LIB*/", lib).replace("/*META*/", meta).replace("/*APP*/", "null")
    left = re.findall(r"\{\{[A-Z_]+\}\}", html)
    if left:
        raise SystemExit(f"not filled in: {left}")
    (out / "index.html").write_text(html, encoding="utf-8")
    page = ms.tool_pages(ROOT / "app", dict(conf, name="SEQ-8"))["backup/index.html"]
    (out / "backup").mkdir(exist_ok=True)
    (out / "backup/index.html").write_text(page, encoding="utf-8")


def main(out, pkg=None, version=None, commit=None, note=""):
    out = Path(out)
    fw = out / "firmware"
    fw.mkdir(parents=True, exist_ok=True)
    conf = read_conf(ROOT / "app/fm1.toml")
    lst = fw / "builds.json"
    builds = json.loads(lst.read_text()) if lst.exists() else []
    if pkg:
        raw = Path(pkg).read_bytes()
        product = ms.product_of(raw)
        if not re.fullmatch(re.escape(conf["id_prefix"]) + r"\d{6}", product):
            raise SystemExit(f"{pkg}: identity {product!r}: not a release build")
        name = f"seq8-{version}.fwsc"
        shutil.copy(pkg, fw / name)
        builds = [b for b in builds if b["version"] != version]
        builds.insert(0, {"version": version, "product": product, "pkg": name, "sha256": hashlib.sha256(raw).hexdigest(),
                          "commit": commit, "date": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d"), "note": note[:120]})
        for b in builds[KEEP:]:
            (fw / b["pkg"]).unlink(missing_ok=True)
        builds = builds[:KEEP]
        lst.write_text(json.dumps(builds, indent=1) + "\n")
    for lic in (ROOT / "base/LICENSES").glob("*.txt"):
        shutil.copy(lic, fw / lic.name)
    shutil.copy(ROOT / "COPYING", fw / "COPYING.txt")
    make_page(out, conf)
    print(f"{out}: {len(builds)} builds, the newest {builds[0]['version'] if builds else 'none'}")


if __name__ == "__main__":
    if len(sys.argv) not in (2, 5, 6):
        sys.exit(__doc__)
    main(*sys.argv[1:])
