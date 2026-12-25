"""G6 requires complete xemu references and successful host runs."""
import os
import shutil
import subprocess
import sys

from check_lift_build import REPO_ROOT, find_exe

sys.path.insert(0, str(REPO_ROOT / "tools/oracle"))
from plan import FINAL, OUT, Plan


def main():
    exe = find_exe()
    if not exe:
        print("[G6 FAIL] Missing PC executable", file=sys.stderr)
        return 1
    failed = 0
    total = 0
    for name in FINAL:
        try:
            plan = Plan(name)
            plan.reference()
            OUT.mkdir(parents=True, exist_ok=True)
            log = OUT / f"{name}.host.log"
            env = os.environ.copy()
            if name == "save_and_reload":
                udata = (OUT / name / "udata").resolve()
                if udata.exists():
                    shutil.rmtree(udata)
                env["RECOMP_SAVE_DIR"] = str(udata)
            with log.open("wb") as err:
                result = subprocess.run([exe, "--verify", name], cwd=REPO_ROOT, env=env,
                                        stdout=subprocess.PIPE, stderr=err, timeout=135)
            count = len(plan.ticks) * len(plan.regions)
            marker = (f"[VERIFY PASS] {name} checkpoints={len(plan.ticks)} "
                      f"comparisons={count} divergences=0")
            if result.returncode or marker.encode() not in result.stdout.splitlines():
                # Never echo kernel dumps to the gate console.
                with log.open("rb") as err:
                    for line in err:
                        if line.startswith((b"tick=", b"first difference ", b"guest fault=")):
                            print(line.decode("ascii", "replace").rstrip(), file=sys.stderr)
                raise ValueError(f"host failed (exit {result.returncode}), see {log.relative_to(REPO_ROOT)}")
            print(marker)
            total += count
        except (OSError, ValueError, TypeError, KeyError, subprocess.TimeoutExpired) as exc:
            print(f"[G6 FAIL] {name}: {exc}", file=sys.stderr)
            failed += 1
    if failed or not total:
        return 1
    print(f"[G6 PASS] {len(FINAL)} scenarios, {total} comparisons, 0 divergences")
    return 0


if __name__ == "__main__":
    sys.exit(main())
