"""The licence gate must reject what the policy forbids (seeded failures)."""
import importlib.util
import os

import pytest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
spec = importlib.util.spec_from_file_location("deps", os.path.join(ROOT, "tools", "license-check", "deps.py"))
deps = importlib.util.module_from_spec(spec)
spec.loader.exec_module(deps)


@pytest.mark.parametrize("expression", [
    "MIT", "Apache-2.0 OR MIT", "MIT/Apache-2.0", "Apache-2.0 / MIT", "(MIT OR Apache-2.0) AND Unicode-3.0",
    "Apache-2.0 WITH LLVM-exception", "BSD-3-Clause OR GPL-2.0-only", "MIT OR Apache-2.0 OR LGPL-2.1-or-later",
])
def test_permissive_expressions_pass(expression):
    assert deps.spdx_allowed(expression)


@pytest.mark.parametrize("expression", [
    "GPL-3.0-only", "AGPL-3.0-or-later", "GPL-2.0-only WITH Classpath-exception-2.0", "LGPL-2.1-only",
    "MIT AND GPL-2.0-only", "(MIT OR Apache-2.0) AND LGPL-3.0-only", "SSPL-1.0", "BUSL-1.1",
    "", "UNKNOWN", "SEE LICENSE IN LICENSE.txt", "MIT OR", "(MIT", "MIT GPL-3.0-only",
])
def test_copyleft_unknown_and_malformed_expressions_fail(expression):
    assert not deps.spdx_allowed(expression)


def component(ecosystem, name, licence):
    return {"ecosystem": ecosystem, "name": name, "version": "1.0.0", "license": licence}


def test_lgpl_is_accepted_only_for_the_dynamically_linked_kernel():
    assert deps.verdict(component("vcpkg", "opencascade", "LGPL-2.1-only"))[0]
    assert not deps.verdict(component("vcpkg", "some-other-lib", "LGPL-2.1-only"))[0]
    assert not deps.verdict(component("cargo", "opencascade", "LGPL-2.1-only"))[0]
    assert not deps.verdict(component("npm", "opencascade", "LGPL-2.1-only"))[0]
    # A different LGPL version for the kernel would need a fresh review.
    assert not deps.verdict(component("vcpkg", "opencascade", "LGPL-3.0-only"))[0]


def test_a_third_party_package_cannot_claim_to_be_ours():
    assert not deps.verdict(component("npm", "left-pad", "UNLICENSED"))[0]
    assert not deps.verdict(component("cargo", "some-crate", "LicenseRef-Proprietary"))[0]
    assert not deps.verdict(component("npm", "no-licence", ""))[0]
