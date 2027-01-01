# Opt-in full replay. Use the stock kernel_passed / kernel_failed checks
# below, including when the standard standalone suite has no replay data.
python
if gdb.lookup_global_symbol("cnn_replay_cycles"):
    gdb.execute("display /u cnn_replay_cycles")
    if not gdb.lookup_global_symbol("cnn_replay_profile"):
        gdb.execute("display /u cnn_camera_cycles")
    else:
        # Print after the final flush and before the shared script detaches.
        # Read only nonempty slots. IDs match the zero-based ZUF op order.
        def cnn_report(event):
            if int(gdb.parse_and_eval("$pc")) != int(gdb.parse_and_eval("(unsigned int)kernel_passed")):
                return
            slots = gdb.parse_and_eval("cnn_replay_profile.samples")
            names = ("Color", "Resize", "Pack", "Decode", "Camera", "Other")
            limit = slots.type.range()[1]+1
            print("CNN slot,calls,cycles")
            for i in range(limit):
                calls = int(slots[i]["calls"])
                if calls:
                    key = "%03d" % i if i < limit-len(names) else names[i-limit]
                    print("CNN %s,%d,%d" % (key,calls,int(slots[i]["ticks"])))
        gdb.events.stop.connect(cnn_report)
end
source verify.gdb
