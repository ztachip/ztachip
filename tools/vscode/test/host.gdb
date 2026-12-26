# SPDX-License-Identifier: Apache-2.0
# At vector_add_done() in the simple test, after zta.py and zta_panel.py
# have loaded, source this file to check the host view against actual DDR.
python
def test_host_view():
    items = _ui_host(["data", "data.z", "data.z[3]", "&data.z[3]", "kernel_passes"])["watches"]
    assert all("error" not in row for row in items), items
    base = _ui_ddr_address("data.z")
    assert _ui_ddr_address("data.z[3]") == _ui_ddr_address("&data.z[3]") == base + 6
    assert int(items[2]["address"], 16) == int(items[3]["value"], 16) == base + 6
    assert any(f["expr"] == "data.z" for f in _ui_members("data", 0)["items"])
    page = _ui_members("data.z", 0)
    assert len(page["items"]) == 32 and page["total"] == 20480
    assert _ui_members("data.z", 32)["items"][0]["expr"] == "data.z[32]"
    actual = _ui_memory("ddr", "data.z", 64)
    assert actual["address"] == base
    for i, row in enumerate(page["items"]):
        assert int(row["hex"], 16) == int.from_bytes(actual["data"][2*i:2*i + 2], "little")
    for bad in ("data.z[20480]", "data.z[-1]", "data.z()", "data.z = 7", "0x80001000"):
        try:
            _ui_memory("ddr", bad, 4)
        except (ValueError, gdb.error, gdb.GdbError):
            continue
        raise AssertionError("Invalid DDR selector was accepted: " + bad)
    print("PASS RISC-V watch, array paging, DDR data and range guards")
test_host_view()
end
