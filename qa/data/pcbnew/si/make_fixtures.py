#!/usr/bin/env python3
"""
kicad-custom SI reflection analysis: writes the qa_pcbnew fixture boards in this folder.

    python3 make_fixtures.py        (from any folder; rewrites the .kicad_pcb/.kicad_pro files)

Each board uses the 4-layer JLC04161H-7628 stackup of feature 2's fixture
(../impedance/jlc04161h_7628.kicad_pcb).  Coordinates are in mm; pad 1 of every footprint sits
at the footprint origin, so "R1.1 (0,0)" is where the footprint is placed.
"""

import json
import math
import os
import re
import uuid

HERE = os.path.dirname( os.path.abspath( __file__ ) )
IMPEDANCE = os.path.join( HERE, "..", "impedance", "jlc04161h_7628" )
NS = uuid.UUID( "6c1b0f7e-5c1e-4d55-9a3c-51e1f1c7a5e5" )


def fmt( v ):
    s = f"{v:.6f}".rstrip( "0" ).rstrip( "." )
    return "0" if s in ( "-0", "" ) else s


class Board:
    def __init__( self, name ):
        self.name = name
        self.nets = [ "" ]
        self.items = []
        self.counter = 0

    def uid( self ):
        self.counter += 1
        return str( uuid.uuid5( NS, f"{self.name}:{self.counter}" ) )

    def net( self, name ):
        if name is None or name == "":
            return 0
        if name not in self.nets:
            self.nets.append( name )
        return self.nets.index( name )

    def netref( self, name ):
        n = self.net( name )
        return f'(net {n} "{self.nets[n]}")'

    def footprint( self, ref, value, at, pads, layer="F.Cu", lib="SI:R_0402", dnp=False ):
        """pads: list of (number, (dx, dy), (w, h), net)"""
        x, y = at
        out = [ f'\t(footprint "{lib}"', f'\t\t(layer "{layer}")', f'\t\t(uuid "{self.uid()}")',
                f'\t\t(at {fmt( x )} {fmt( y )})' ]
        if dnp:
            out.append( '\t\t(attr smd dnp)' )
        side = "F" if layer == "F.Cu" else "B"
        for prop, text, dy in ( ( "Reference", ref, -1.2 ), ( "Value", value, 1.2 ) ):
            out += [ f'\t\t(property "{prop}" "{text}"', f'\t\t\t(at 0 {fmt( dy )} 0)',
                     f'\t\t\t(layer "{side}.Fab")', f'\t\t\t(uuid "{self.uid()}")',
                     '\t\t\t(effects (font (size 0.5 0.5) (thickness 0.08)))', '\t\t)' ]
        for number, ( dx, dy ), ( w, h ), net in pads:
            n = self.net( net )
            netpart = f' (net {n} "{self.nets[n]}")' if n else ""
            out += [ f'\t\t(pad "{number}" smd rect (at {fmt( dx )} {fmt( dy )}) (size {fmt( w )} {fmt( h )})'
                     f' (layers "{side}.Cu" "{side}.Mask" "{side}.Paste"){netpart} (uuid "{self.uid()}"))' ]
        out.append( '\t)' )
        self.items.append( "\n".join( out ) )

    def r0402( self, ref, value, pad1, net1, pad2_dir=( -1, 0 ), net2=None, size=( 0.5, 0.5 ), dnp=False ):
        """A 2-pad part with pad 1 at pad1 and pad 2 1 mm away in pad2_dir"""
        self.footprint( ref, value, pad1, [ ( "1", ( 0, 0 ), size, net1 ),
                                            ( "2", pad2_dir, size, net2 ) ], dnp=dnp )

    def segment( self, a, b, net, width=0.2, layer="F.Cu" ):
        self.items.append( f'\t(segment (start {fmt( a[0] )} {fmt( a[1] )}) (end {fmt( b[0] )} {fmt( b[1] )})'
                           f' (width {fmt( width )}) (layer "{layer}") (net {self.net( net )})'
                           f' (uuid "{self.uid()}"))' )

    def path( self, pts, net, width=0.2, layer="F.Cu" ):
        for a, b in zip( pts, pts[1:] ):
            self.segment( a, b, net, width, layer )

    def arc( self, a, mid, b, net, width=0.2, layer="F.Cu" ):
        self.items.append( f'\t(arc (start {fmt( a[0] )} {fmt( a[1] )}) (mid {fmt( mid[0] )} {fmt( mid[1] )})'
                           f' (end {fmt( b[0] )} {fmt( b[1] )}) (width {fmt( width )}) (layer "{layer}")'
                           f' (net {self.net( net )}) (uuid "{self.uid()}"))' )

    def via( self, at, net, size=0.6, drill=0.3, layers=( "F.Cu", "B.Cu" ) ):
        self.items.append( f'\t(via (at {fmt( at[0] )} {fmt( at[1] )}) (size {fmt( size )})'
                           f' (drill {fmt( drill )}) (layers "{layers[0]}" "{layers[1]}")'
                           f' (net {self.net( net )}) (uuid "{self.uid()}"))' )

    def zone( self, pts, net, layer="F.Cu", teardrop=False ):
        n = self.net( net )
        name = ' (name "$teardrop_padvia$")' if teardrop else ""
        attr = "\n\t\t(attr (teardrop (type padvia)))" if teardrop else ""
        prio = 30000 if teardrop else 0
        xy = " ".join( f"(xy {fmt( x )} {fmt( y )})" for x, y in pts )
        self.items.append( f'\t(zone (net {n}) (net_name "{self.nets[n]}") (layer "{layer}")'
                           f' (uuid "{self.uid()}"){name} (hatch edge 0.5)\n\t\t(priority {prio}){attr}\n'
                           '\t\t(connect_pads yes (clearance 0))\n\t\t(min_thickness 0.0254)'
                           ' (filled_areas_thickness no)\n'
                           '\t\t(fill (thermal_gap 0.5) (thermal_bridge_width 0.5))\n'
                           f'\t\t(polygon (pts {xy}))\n\t)' )

    def write( self, aProject=None ):
        with open( IMPEDANCE + ".kicad_pcb" ) as f:
            src = f.read()
        head = src[: src.index( "\t(net 0" )]
        nets = "".join( f'\t(net {i} "{n}")\n' for i, n in enumerate( self.nets ) )
        body = "\n".join( self.items )
        with open( os.path.join( HERE, self.name + ".kicad_pcb" ), "w" ) as f:
            f.write( head + nets + body + "\n)\n" )

        with open( IMPEDANCE + ".kicad_pro" ) as f:
            pro = json.load( f )
        pro["meta"]["filename"] = self.name + ".kicad_pro"
        if aProject:
            aProject( pro )
        with open( os.path.join( HERE, self.name + ".kicad_pro" ), "w" ) as f:
            json.dump( pro, f, indent=2 )
            f.write( "\n" )


def chip4( b, ref, pad1, pads, size=( 0.5, 0.5 ), value="IC" ):
    """A 4-pad 'IC' (so it has more pads than a 2-pad part): pads = [(number, (dx,dy), net)]"""
    b.footprint( ref, value, pad1, [ ( n, d, size, net ) for n, d, net in pads ], lib="SI:IC4" )


def si_topology():
    b = Board( "si_topology" )

    # STRAIGHT: R1.1 (0,0) -> R2.1 (100,0), pad centre to pad centre
    b.r0402( "R1", "10k", ( 0, 0 ), "STRAIGHT" )
    b.r0402( "R2", "10k", ( 100, 0 ), "STRAIGHT", ( 1, 0 ) )
    b.segment( ( 0, 0 ), ( 100, 0 ), "STRAIGHT" )

    # BENT: (0,10) -> (50,10) -> (80,40) -> (80,70), with a 0.5 um segment at the (50,10) corner
    b.r0402( "R3", "10k", ( 0, 10 ), "BENT" )
    b.r0402( "R4", "10k", ( 80, 70 ), "BENT", ( 0, 1 ) )
    b.path( [ ( 0, 10 ), ( 50, 10 ), ( 50.0005, 10 ), ( 80, 40 ), ( 80, 70 ) ], "BENT" )

    # ARC: R5.1 (0,80) -> 90 deg arc, radius 10 mm, centre (0,90) -> R6.1 (10,90)
    b.r0402( "R5", "10k", ( 0, 80 ), "ARC" )
    b.r0402( "R6", "10k", ( 10, 90 ), "ARC", ( 0, 1 ) )
    s = 10 * math.sqrt( 0.5 )
    b.arc( ( 0, 80 ), ( s, 90 - s ), ( 10, 90 ), "ARC" )

    # VIA: R7.1 (0,20) -> 30 mm F.Cu -> via -> 40 mm In2.Cu -> via -> 10 mm F.Cu -> R8.1 (80,20)
    b.r0402( "R7", "10k", ( 0, 20 ), "VIA" )
    b.r0402( "R8", "10k", ( 80, 20 ), "VIA", ( 1, 0 ) )
    b.segment( ( 0, 20 ), ( 30, 20 ), "VIA" )
    b.via( ( 30, 20 ), "VIA" )
    b.segment( ( 30, 20 ), ( 70, 20 ), "VIA", layer="In2.Cu" )
    b.via( ( 70, 20 ), "VIA" )
    b.segment( ( 70, 20 ), ( 80, 20 ), "VIA" )

    # TEE: U1.1 (0,30) -> R9.1 (50,30) as one track; stub (20,30) -> R10.1 (20,40)
    chip4( b, "U1", ( 0, 30 ), [ ( "1", ( 0, 0 ), "TEE" ), ( "2", ( -1, 0 ), None ),
                                 ( "3", ( -1, -1 ), None ), ( "4", ( 0, -1 ), None ) ] )
    b.r0402( "R9", "10k", ( 50, 30 ), "TEE", ( 1, 0 ) )
    b.r0402( "R10", "10k", ( 20, 40 ), "TEE", ( 0, 1 ) )
    b.segment( ( 0, 30 ), ( 50, 30 ), "TEE" )
    b.segment( ( 20, 30 ), ( 20, 40 ), "TEE" )

    # NECK (moved from y 50 to y 120: BENT runs down x = 80 there): 40 mm @ 0.3, 5 mm @ 0.15,
    # 40 mm @ 0.3
    b.r0402( "R11", "10k", ( 0, 120 ), "NECK" )
    b.r0402( "R12", "10k", ( 85, 120 ), "NECK", ( 1, 0 ) )
    b.segment( ( 0, 120 ), ( 40, 120 ), "NECK", 0.3 )
    b.segment( ( 40, 120 ), ( 45, 120 ), "NECK", 0.15 )
    b.segment( ( 45, 120 ), ( 85, 120 ), "NECK", 0.3 )

    # STUB: R13.1 -> 20 mm -> dangling end
    b.r0402( "R13", "10k", ( 0, 130 ), "STUB" )
    b.segment( ( 0, 130 ), ( 20, 130 ), "STUB" )

    # VIP: via in R14.1 -> 30 mm In2.Cu -> via in R15.1
    b.r0402( "R14", "10k", ( 0, 140 ), "VIP" )
    b.r0402( "R15", "10k", ( 30, 140 ), "VIP", ( 1, 0 ) )
    b.via( ( 0, 140 ), "VIP" )
    b.segment( ( 0, 140 ), ( 30, 140 ), "VIP", layer="In2.Cu" )
    b.via( ( 30, 140 ), "VIP" )

    # UNROUTED: two pads, no copper
    b.r0402( "R16", "10k", ( 0, 150 ), "UNROUTED" )
    b.r0402( "R17", "10k", ( 20, 150 ), "UNROUTED", ( 1, 0 ) )

    # ZONED: STRAIGHT's copy, a 5 x 5 mm F.Cu zone on the net and a teardrop at R20.1
    b.r0402( "R20", "10k", ( 0, 160 ), "ZONED" )
    b.r0402( "R21", "10k", ( 100, 160 ), "ZONED", ( 1, 0 ) )
    b.segment( ( 0, 160 ), ( 100, 160 ), "ZONED" )
    b.zone( [ ( 40, 157.5 ), ( 45, 157.5 ), ( 45, 162.5 ), ( 40, 162.5 ) ], "ZONED" )
    b.zone( [ ( 0.25, 159.75 ), ( 0.25, 160.25 ), ( 1.2, 160.1 ), ( 1.2, 159.9 ) ], "ZONED", teardrop=True )

    # DP_P / DP_N: 0.2 mm wide, 0.15 mm gap (0.35 mm between centres), F.Cu.
    # P: U2.1 (0,60) -> (50,60) -> R18.1 (55,60); N: U2.2 (0,60.35) -> (50,60.35) -> R18.2 (50,65)
    chip4( b, "U2", ( 0, 60 ), [ ( "1", ( 0, 0 ), "DP_P" ), ( "2", ( 0, 0.35 ), "DP_N" ),
                                 ( "3", ( -1, 0 ), None ), ( "4", ( -1, 0.35 ), None ) ],
           size=( 0.25, 0.25 ) )
    b.footprint( "R18", "100R", ( 55, 60 ), [ ( "1", ( 0, 0 ), ( 0.25, 0.25 ), "DP_P" ),
                                              ( "2", ( -5, 5 ), ( 0.25, 0.25 ), "DP_N" ) ] )
    b.path( [ ( 0, 60 ), ( 50, 60 ), ( 55, 60 ) ], "DP_P" )
    b.path( [ ( 0, 60.35 ), ( 50, 60.35 ), ( 50, 65 ) ], "DP_N" )

    b.write()


# Feature 2's 50 ohm width for F.Cu over In1.Cu on JLC04161H-7628 (BOARD_IMPEDANCE::SolveWidth;
# SiGolden/LineGoldenNetlists checks it)
WIDTH_50 = 0.349699


def si_line_50ohm():
    """SIG50 (netclass SE50, feature 2's profile): R1.1 (0,0) -> 100 mm on F.Cu -> R2.1 (100,0)"""
    b = Board( "si_line_50ohm" )
    b.r0402( "R1", "10k", ( 0, 0 ), "SIG50" )
    b.r0402( "R2", "10k", ( 100, 0 ), "SIG50", ( 1, 0 ) )
    b.segment( ( 0, 0 ), ( 100, 0 ), "SIG50", width=WIDTH_50 )
    b.write()


def xsignals_auto( pro ):
    """feature 4's xSignals on (Auto), so series parts join chains"""
    pro["kicad_custom_xsignals"] = { "chain_names": {}, "mode": "auto", "terminals": {}, "version": 1 }


def si_chain():
    b = Board( "si_chain" )

    # U1.1 (0,0) -> 20 mm NET_A -> R1 (33R) -> 30 mm NET_B -> U2.1 (51,0)
    chip4( b, "U1", ( 0, 0 ), [ ( "1", ( 0, 0 ), "NET_A" ), ( "2", ( -1, 0 ), None ), ( "3", ( -1, 1 ), None ),
                                ( "4", ( 0, 1 ), None ) ] )
    b.r0402( "R1", "33R", ( 20, 0 ), "NET_A", ( 1, 0 ), "NET_B" )
    b.segment( ( 0, 0 ), ( 20, 0 ), "NET_A" )
    b.segment( ( 21, 0 ), ( 51, 0 ), "NET_B" )
    chip4( b, "U2", ( 51, 0 ), [ ( "1", ( 0, 0 ), "NET_B" ), ( "2", ( 1, 0 ), None ), ( "3", ( 1, 1 ), None ),
                                 ( "4", ( 0, 1 ), None ) ] )

    # Third chain, R2 = 0R: U3.1 (0,10) -> NET_C -> R2 -> NET_D -> U4.1 (21,10)
    # Fourth, R3 valued "DNP" (text only, so it still bridges): U5 -> NET_E -> R3 -> NET_F -> U6
    # Fifth, R4 with the DNP attribute (never bridges): U7 -> NET_G -> R4 -> NET_H -> U8
    for y, ( ua, ub ), ref, value, ( n1, n2 ), dnp in (
            ( 10, ( "U3", "U4" ), "R2", "0R", ( "NET_C", "NET_D" ), False ),
            ( 20, ( "U5", "U6" ), "R3", "DNP", ( "NET_E", "NET_F" ), False ),
            ( 30, ( "U7", "U8" ), "R4", "10k", ( "NET_G", "NET_H" ), True ) ):
        chip4( b, ua, ( 0, y ), [ ( "1", ( 0, 0 ), n1 ), ( "2", ( -1, 0 ), None ), ( "3", ( -1, 1 ), None ),
                                  ( "4", ( 0, 1 ), None ) ] )
        b.r0402( ref, value, ( 10, y ), n1, ( 1, 0 ), n2, dnp=dnp )
        b.segment( ( 0, y ), ( 10, y ), n1 )
        b.segment( ( 11, y ), ( 21, y ), n2 )
        chip4( b, ub, ( 21, y ), [ ( "1", ( 0, 0 ), n2 ), ( "2", ( 1, 0 ), None ), ( "3", ( 1, 1 ), None ),
                                   ( "4", ( 0, 1 ), None ) ] )

    # DP_P/DP_N (0.2 mm, gap 0.15 mm) from U9 through C1/C2 (100n) to DPC_P/DPC_N and U10:
    # 20 mm before the caps, 20 mm after
    chip4( b, "U9", ( 0, 40 ), [ ( "1", ( 0, 0 ), "DP_P" ), ( "2", ( 0, 0.35 ), "DP_N" ),
                                 ( "3", ( -1, 0 ), None ), ( "4", ( -1, 0.35 ), None ) ], size=( 0.25, 0.25 ) )
    b.r0402( "C1", "100n", ( 20, 40 ), "DP_P", ( 1, 0 ), "DPC_P", size=( 0.25, 0.25 ) )
    b.r0402( "C2", "100n", ( 20, 40.35 ), "DP_N", ( 1, 0 ), "DPC_N", size=( 0.25, 0.25 ) )
    b.segment( ( 0, 40 ), ( 20, 40 ), "DP_P" )
    b.segment( ( 0, 40.35 ), ( 20, 40.35 ), "DP_N" )
    b.segment( ( 21, 40 ), ( 41, 40 ), "DPC_P" )
    b.segment( ( 21, 40.35 ), ( 41, 40.35 ), "DPC_N" )
    chip4( b, "U10", ( 41, 40 ), [ ( "1", ( 0, 0 ), "DPC_P" ), ( "2", ( 0, 0.35 ), "DPC_N" ),
                                   ( "3", ( 1, 0 ), None ), ( "4", ( 1, 0.35 ), None ) ], size=( 0.25, 0.25 ) )

    b.write( xsignals_auto )


if __name__ == "__main__":
    si_topology()
    si_line_50ohm()
    si_chain()
