### Examples

    (version 1)

    (rule HV
       (constraint clearance (min 1.5mm))
       (condition "A.hasNetclass('HV')"))


    (rule HV
       (layer outer)
       (constraint clearance (min 1.5mm))
       (condition "A.hasNetclass('HV')"))


    (rule HV_HV
       # wider clearance between HV tracks
       (constraint clearance (min "1.5mm + 2.0mm"))
       (condition "A.hasNetclass('HV') && B.hasNetclass('HV')"))


    (rule HV_unshielded
       (constraint clearance (min 2mm))
       (condition "A.hasNetclass('HV') && !A.enclosedByArea('Shield*')"))


    (rule heavy_thermals
       (constraint thermal_spoke_width (min 0.5mm))
       (condition "A.hasNetclass('HV')"))

    # --- Net chain rules: multi-net signals through series passives ---

    # Total routed length of every chain whose name starts with DDR_DQ.
    (rule "DDR_DQ chain length"
       (constraint net_chain_length (min 40mm) (max 60mm))
       (condition "A.inNetChain('DDR_DQ*')") )

    # A DDR byte lane through series resistors (or resistor arrays): every DQ chain,
    # DM0 and the plain DQS0 pair within 0.5 mm of the longest.
    (rule "DDR byte lane skew"
       (constraint net_chain_skew (max 0.5mm))
       (condition "A.inNetChain('DQ*') || A.inNetChain('DM0') || A.NetName == 'DQS0_*'") )

    # Stub branches off the trunk of any DDR chain may not exceed 2 mm.
    (rule "DDR stub length"
       (constraint stub_length (max 2mm))
       (condition "A.inNetChain('DDR_*')") )

    # Tighter clearance for any net that belongs to a chain.
    (rule "chain members tighter clearance"
       (constraint clearance (min 0.2mm))
       (condition "A.hasNetChain()") )
<br><br>


