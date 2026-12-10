/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <si/si_circuit_builder.h>

#include <algorithm>
#include <cmath>
#include <set>

#include <wx/intl.h>

#include <board.h>
#include <board_design_settings.h>
#include <board_stackup_manager/board_stackup.h>
#include <footprint.h>
#include <pad.h>
#include <pcb_track.h>
#include <string_utils.h>

#include <si/si_ibis_provider.h>
#include <si/si_line_params.h>
#include <si/si_models.h>
#include <si/si_topology.h>


namespace
{

std::string num( double aValue )
{
    return wxString::Format( wxS( "%.4g" ), aValue ).ToStdString();
}


class CIRCUIT_BUILDER
{
public:
    CIRCUIT_BUILDER( const BOARD& aBoard, const SI_TOPOLOGY& aTopology, const SI_CHAIN& aChain,
                     const SI_SETUP& aSetup, const SI_LINE_PARAMS_SOURCE& aParams, const SI_IBIS_PROVIDER* aIbis ) :
            m_board( aBoard ),
            m_topo( aTopology ),
            m_chain( aChain ),
            m_setup( aSetup ),
            m_params( aParams ),
            m_ibis( aIbis ),
            m_stackup( aBoard.GetDesignSettings().GetStackupDescriptor() )
    {
    }

    SI_BUILD_RESULT Build();

private:
    bool checkEndpoints();
    void addNodes();
    int  nodeOn( int aTopoNode, PCB_LAYER_ID aLayer ) const;
    void addVias();
    bool addEdges();
    bool addEndpoints();
    bool addSeriesParts();
    void finish();
    double tStop() const;

    double viaEpsR( const PCB_VIA& aVia ) const;
    void   addStubC( int aNode, const PCB_VIA& aVia, PCB_LAYER_ID aFrom, PCB_LAYER_ID aTo, double aPad,
                     double aAntipad, double aEr, const std::string& aLabel );

    /// The N-side pad of @a aPad's footprint (pairs), or null
    const PAD* partnerPad( const PAD& aPad ) const;

    const BOARD&                 m_board;
    const SI_TOPOLOGY&           m_topo;
    const SI_CHAIN&              m_chain;
    const SI_SETUP&              m_setup;
    const SI_LINE_PARAMS_SOURCE& m_params;
    const SI_IBIS_PROVIDER*      m_ibis;
    const BOARD_STACKUP&         m_stackup;

    SI_BUILD_RESULT                        m_result;
    std::set<int>                          m_side;      ///< the setup net's side of the chain
    std::map<wxString, const PAD*>         m_pads;      ///< every pad in the topology by name
    std::vector<std::vector<PCB_LAYER_ID>> m_viaLayers; ///< per topology node with a via
    std::vector<std::map<PCB_LAYER_ID, int>> m_layerNode; ///< per topology node: circuit node per layer
    std::vector<int>                       m_node;      ///< per topology node: its circuit node
    double                                 m_sumTd = 0;
};


bool CIRCUIT_BUILDER::checkEndpoints()
{
    if( !m_topo.unreachedPads.empty() )
    {
        wxString list;

        for( const PAD* pad : m_topo.unreachedPads )
            list << ( list.IsEmpty() ? wxS( "" ) : wxS( ", " ) ) << SiPadName( *pad );

        m_result.error = wxString::Format( _( "The net isn't fully routed: %s not connected." ), list );
        return false;
    }

    int drivers = 0, receivers = 0;

    for( const SI_ENDPOINT& ep : m_setup.endpoints )
    {
        if( !m_pads.count( ep.pad ) )
        {
            m_result.warnings.push_back( wxString::Format( _( "Pad %s is no longer on the net." ), ep.pad ) );
            continue;
        }

        drivers += ep.role == SI_ROLE::DRIVER;
        receivers += ep.role == SI_ROLE::RECEIVER;
    }

    if( drivers == 0 )
    {
        m_result.error = _( "Choose a driver pad." );
        return false;
    }

    if( receivers == 0 )
    {
        m_result.error = _( "Choose at least one receiver pad." );
        return false;
    }

    return true;
}


void CIRCUIT_BUILDER::addNodes()
{
    SI_CIRCUIT& c = m_result.circuit;
    int         vias = 0, junctions = 0, opens = 0;

    m_viaLayers.resize( m_topo.nodes.size() );
    m_layerNode.resize( m_topo.nodes.size() );
    m_node.resize( m_topo.nodes.size(), 0 );

    for( size_t i = 0; i < m_topo.nodes.size(); ++i )
    {
        const SI_TOPO_NODE& node = m_topo.nodes[i];
        std::string         name;
        wxString            padName;
        PCB_LAYER_ID        ownLayer = UNDEFINED_LAYER;

        switch( node.kind )
        {
        case SI_NODE_KIND::PAD:
        {
            const PAD* pad = static_cast<const PAD*>( node.item );
            padName = SiPadName( *pad );
            name = padName.ToStdString();
            ownLayer = node.layer;
            m_pads[padName] = pad;
            break;
        }

        case SI_NODE_KIND::VIA:      name = "via" + std::to_string( ++vias ); break;
        case SI_NODE_KIND::JUNCTION: name = "j" + std::to_string( ++junctions ); break;
        case SI_NODE_KIND::OPEN:     name = "open" + std::to_string( ++opens ); break;
        }

        if( !node.via )
        {
            m_node[i] = c.AddNode( name );

            if( node.kind == SI_NODE_KIND::PAD )
                m_result.padNodes[padName] = m_node[i];

            continue;
        }

        // A via (or a pad with a via in it): a node per layer it joins, in stackup order
        std::set<PCB_LAYER_ID> layers;

        for( int e : node.edges )
            layers.insert( m_topo.edges[e].layer );

        if( ownLayer != UNDEFINED_LAYER )
            layers.insert( ownLayer );

        std::vector<PCB_LAYER_ID>& ordered = m_viaLayers[i];
        ordered.assign( layers.begin(), layers.end() );
        std::sort( ordered.begin(), ordered.end(),
                   []( PCB_LAYER_ID a, PCB_LAYER_ID b )
                   {
                       return CopperLayerToOrdinal( a ) < CopperLayerToOrdinal( b );
                   } );

        for( PCB_LAYER_ID layer : ordered )
        {
            std::string layerName = LayerName( layer ).ToStdString();
            int         n = ( layer == ownLayer ) ? c.AddNode( name ) : c.AddNode( name + "_" + layerName );
            m_layerNode[i][layer] = n;
        }

        m_node[i] = ownLayer != UNDEFINED_LAYER ? m_layerNode[i][ownLayer]
                                                : ( ordered.empty() ? c.AddNode( name ) : m_layerNode[i][ordered[0]] );

        if( node.kind == SI_NODE_KIND::PAD )
            m_result.padNodes[padName] = m_node[i];
    }
}


int CIRCUIT_BUILDER::nodeOn( int aTopoNode, PCB_LAYER_ID aLayer ) const
{
    auto it = m_layerNode[aTopoNode].find( aLayer );
    return it != m_layerNode[aTopoNode].end() ? it->second : m_node[aTopoNode];
}


double CIRCUIT_BUILDER::viaEpsR( const PCB_VIA& aVia ) const
{
    // Thickness-weighted over the dielectrics between the via's outer layers
    double sumT = 0, sumTEr = 0;
    bool   inside = false;

    for( const BOARD_STACKUP_ITEM* item : m_stackup.GetList() )
    {
        if( item->GetType() == BS_ITEM_TYPE_COPPER )
        {
            if( item->GetBrdLayerId() == aVia.TopLayer() )
                inside = true;
            else if( item->GetBrdLayerId() == aVia.BottomLayer() )
                break;

            continue;
        }

        if( !inside || item->GetType() != BS_ITEM_TYPE_DIELECTRIC )
            continue;

        for( int i = 0; i < item->GetSublayersCount(); ++i )
        {
            sumT += item->GetThickness( i );
            sumTEr += item->GetThickness( i ) * item->GetEpsilonR( i );
        }
    }

    return sumT > 0 ? sumTEr / sumT : 4.5;
}


void CIRCUIT_BUILDER::addStubC( int aNode, const PCB_VIA& aVia, PCB_LAYER_ID aFrom, PCB_LAYER_ID aTo, double aPad,
                                double aAntipad, double aEr, const std::string& aLabel )
{
    if( aFrom == aTo || aFrom == UNDEFINED_LAYER || aTo == UNDEFINED_LAYER )
        return;

    int t = m_stackup.GetLayerDistance( aFrom, aTo );

    if( t <= 0 )
        return;

    SI_VIA_PARASITICS stub = SiViaParasitics( t * 1e-9, aPad, aAntipad, aVia.GetDrillValue() * 1e-9, aEr );
    m_result.circuit.lumped.push_back( { SI_LUMPED::KIND::C, aNode, 0, stub.c, aLabel } );
}


void CIRCUIT_BUILDER::addVias()
{
    SI_CIRCUIT& c = m_result.circuit;

    for( size_t i = 0; i < m_topo.nodes.size(); ++i )
    {
        const PCB_VIA*                   via = m_topo.nodes[i].via;
        const std::vector<PCB_LAYER_ID>& layers = m_viaLayers[i];

        if( !via || layers.empty() )
            continue;

        PCB_LAYER_ID first = layers.front();
        PCB_LAYER_ID last = layers.back();
        double       pad = via->GetWidth( first ) * 1e-9;
        double       antipad = pad + 2 * via->GetOwnClearance( first ) * 1e-9;
        double       hole = via->GetDrillValue() * 1e-9;
        double       er = viaEpsR( *via );
        std::string  where = c.NodeName( m_node[i] );

        // No clearance would make the barrel capacitance infinite
        antipad = std::max( antipad, pad + 0.1e-3 );

        for( size_t k = 0; k + 1 < layers.size(); ++k )
        {
            int t = m_stackup.GetLayerDistance( layers[k], layers[k + 1] );

            if( t <= 0 )
                continue;

            SI_VIA_PARASITICS pi = SiViaParasitics( t * 1e-9, pad, antipad, hole, er );
            int               a = m_layerNode[i].at( layers[k] );
            int               b = m_layerNode[i].at( layers[k + 1] );
            std::string       label = "via " + where + " " + LayerName( layers[k] ).ToStdString() + "-"
                                + LayerName( layers[k + 1] ).ToStdString();

            c.lumped.push_back( { SI_LUMPED::KIND::C, a, 0, pi.c / 2, label } );
            c.lumped.push_back( { SI_LUMPED::KIND::L, a, b, pi.l, label } );
            c.lumped.push_back( { SI_LUMPED::KIND::C, b, 0, pi.c / 2, label } );
        }

        // The unused barrel above the first layer and below the last, to the backdrill if any
        PCB_LAYER_ID top = via->TopLayer();
        PCB_LAYER_ID bottom = via->BottomLayer();
        BACKDRILL_MODE mode = via->GetBackdrillMode();

        if( ( mode == BACKDRILL_MODE::BACKDRILL_TOP || mode == BACKDRILL_MODE::BACKDRILL_BOTH )
            && via->GetTopBackdrillLayer() != UNDEFINED_LAYER )
        {
            top = via->GetTopBackdrillLayer();
        }

        if( ( mode == BACKDRILL_MODE::BACKDRILL_BOTTOM || mode == BACKDRILL_MODE::BACKDRILL_BOTH )
            && via->GetBottomBackdrillLayer() != UNDEFINED_LAYER )
        {
            bottom = via->GetBottomBackdrillLayer();
        }

        if( CopperLayerToOrdinal( top ) < CopperLayerToOrdinal( first ) )
            addStubC( m_layerNode[i].at( first ), *via, top, first, pad, antipad, er, "via " + where + " stub" );

        if( CopperLayerToOrdinal( bottom ) > CopperLayerToOrdinal( last ) )
            addStubC( m_layerNode[i].at( last ), *via, last, bottom, pad, antipad, er, "via " + where + " stub" );
    }
}


bool CIRCUIT_BUILDER::addEdges()
{
    SI_CIRCUIT& c = m_result.circuit;

    for( size_t i = 0; i < m_topo.edges.size(); ++i )
    {
        const SI_TOPO_EDGE& e = m_topo.edges[i];
        wxString            error;

        if( e.partner < 0 )
        {
            std::optional<SI_LINE_MODEL> model = m_params.Single( e.layer, e.width, &error );

            if( !model )
            {
                m_result.error = error;
                return false;
            }

            double lengthM = e.length * 1e-9;
            double td = model->tdPerM * lengthM;
            m_sumTd += td;

            c.lines.push_back( { nodeOn( e.a, e.layer ), nodeOn( e.b, e.layer ), SiRlgc( *model ), lengthM,
                                 "e" + std::to_string( i ) + " " + LayerName( e.layer ).ToStdString()
                                         + " w=" + num( e.width / 1e6 ) + " len=" + num( e.length / 1e6 )
                                         + " z0=" + num( model->z0 ) + " td=" + num( td * 1e9 ) } );
            continue;
        }

        if( e.partner < (int) i )
            continue;   // done with its partner

        const SI_TOPO_EDGE* p = &e;
        const SI_TOPO_EDGE* n = &m_topo.edges[e.partner];
        int                 pIdx = (int) i, nIdx = e.partner;

        if( !m_side.count( p->netCode ) && m_side.count( n->netCode ) )
        {
            std::swap( p, n );
            std::swap( pIdx, nIdx );
        }

        // N's ends facing P's a and b
        int  na = n->a, nb = n->b;
        auto dist = [&]( int x, int y )
        {
            return ( m_topo.nodes[x].pos - m_topo.nodes[y].pos ).EuclideanNorm();
        };

        if( dist( p->a, na ) + dist( p->b, nb ) > dist( p->a, nb ) + dist( p->b, na ) )
            std::swap( na, nb );

        int width = p->width;

        if( p->width != n->width )
        {
            width = ( p->width + n->width ) / 2;

            if( std::abs( p->width - n->width ) > 0.1 * std::max( p->width, n->width ) )
            {
                m_result.warnings.push_back( wxString::Format( _( "Coupled widths differ (%g / %g mm): using %g mm." ),
                                                               p->width / 1e6, n->width / 1e6, width / 1e6 ) );
            }
        }

        int                          gap = ( p->gap + n->gap ) / 2;
        std::optional<SI_PAIR_MODEL> model = m_params.Coupled( p->layer, width, gap, &error );

        if( !model )
        {
            m_result.error = error;
            return false;
        }

        double lengthM = ( p->length + n->length ) / 2.0 * 1e-9;
        double td = std::max( model->even.tdPerM, model->odd.tdPerM ) * lengthM;
        m_sumTd += td;

        c.coupled.push_back( { nodeOn( p->a, p->layer ), nodeOn( na, n->layer ), nodeOn( p->b, p->layer ),
                               nodeOn( nb, n->layer ), SiMaxwell( *model ), lengthM,
                               "e" + std::to_string( pIdx ) + "+e" + std::to_string( nIdx ) + " "
                                       + LayerName( p->layer ).ToStdString() + " w=" + num( width / 1e6 )
                                       + " s=" + num( gap / 1e6 ) + " len=" + num( lengthM * 1e3 )
                                       + " z0e=" + num( model->even.z0 ) + " z0o=" + num( model->odd.z0 )
                                       + " td=" + num( td * 1e9 ) } );
    }

    return true;
}


const PAD* CIRCUIT_BUILDER::partnerPad( const PAD& aPad ) const
{
    if( !m_setup.diffPair )
        return nullptr;

    const FOOTPRINT* fp = aPad.GetParentFootprint();

    for( const auto& [name, pad] : m_pads )   // natural order isn't needed: one N pad per part
    {
        if( pad != &aPad && pad->GetParentFootprint() == fp && !m_side.count( pad->GetNetCode() ) )
            return pad;
    }

    return nullptr;
}


bool CIRCUIT_BUILDER::addEndpoints()
{
    SI_CIRCUIT& c = m_result.circuit;

    auto probe = [&]( int aNode )
    {
        if( std::find( c.probes.begin(), c.probes.end(), aNode ) == c.probes.end() )
            c.probes.push_back( aNode );
    };

    for( const SI_ENDPOINT& ep : m_setup.endpoints )
    {
        auto it = m_pads.find( ep.pad );

        if( it == m_pads.end() || ep.role == SI_ROLE::OFF )
            continue;

        if( ep.kind == SI_MODEL_KIND::IBIS && !m_ibis )
        {
            m_result.error = wxString::Format( _( "%s uses an IBIS model, which can't be loaded here." ), ep.pad );
            return false;
        }

        const PAD*              partner = partnerPad( *it->second );
        std::vector<int>        nodes = { m_result.padNodes.at( ep.pad ) };
        std::vector<bool>       positive = { true };
        std::vector<const PAD*> pads = { it->second };

        if( partner )
        {
            nodes.push_back( m_result.padNodes.at( SiPadName( *partner ) ) );
            positive.push_back( false );
            pads.push_back( partner );
        }
        else if( m_setup.diffPair )
        {
            m_result.warnings.push_back( wxString::Format( _( "%s has no pad on the other net of the pair." ),
                                                           ep.pad ) );
        }

        for( size_t k = 0; k < nodes.size(); ++k )
        {
            std::string name = c.NodeName( nodes[k] );

            bool        up = m_setup.rising == positive[k];
            bool        driver = ep.role == SI_ROLE::DRIVER;

            if( ep.kind == SI_MODEL_KIND::IBIS )
            {
                // The pad number is the IBIS pin; the driver switches once and stays switched
                wxString                 error;
                std::optional<SI_SUBCKT> sub = m_ibis->Subckt( ep.ibis, pads[k]->GetNumber(), driver, !up,
                                                               m_setup.tr, 2 * tStop(), &error );

                if( !sub )
                {
                    m_result.error = wxString::Format( _( "IBIS model for %s: %s" ), SiPadName( *pads[k] ), error );
                    return false;
                }

                sub->nodes = { 0, nodes[k] };
                sub->label = ( driver ? "driver " : "receiver " ) + name;
                c.subckts.push_back( *sub );
            }
            else if( driver )
            {
                double low = 0.0, high = m_setup.vHigh;

                c.sources.push_back( { nodes[k], up ? low : high, up ? high : low, m_setup.tr, m_setup.tr, ep.rs,
                                       "driver " + name } );
            }
            else if( ep.cIn > 0 )
            {
                c.lumped.push_back( { SI_LUMPED::KIND::C, nodes[k], 0, ep.cIn, "C_in " + name } );
            }

            if( !driver && ep.rTerm )
            {
                c.sources.push_back( { nodes[k], ep.vTerm, ep.vTerm, 0.0, m_setup.tr, *ep.rTerm,
                                       "termination " + name } );
            }

            probe( nodes[k] );
        }

        if( ep.role == SI_ROLE::RECEIVER && ep.rDiff && nodes.size() == 2 )
            c.lumped.push_back( { SI_LUMPED::KIND::R, nodes[0], nodes[1], *ep.rDiff, "R_diff " + ep.pad.ToStdString() } );
    }

    return true;
}


bool CIRCUIT_BUILDER::addSeriesParts()
{
    SI_CIRCUIT& c = m_result.circuit;

    for( const SI_SERIES_PART& part : m_chain.parts )
    {
        if( !part.part || !part.a || !part.b )
            continue;

        wxString ref = part.part->GetReference();
        auto     a = m_result.padNodes.find( SiPadName( *part.a ) );
        auto     b = m_result.padNodes.find( SiPadName( *part.b ) );

        if( a == m_result.padNodes.end() || b == m_result.padNodes.end() )
            continue;   // a pad the topology didn't reach is already an error

        // The kind by reference prefix: C, L, R or a resistor network (RN, RA, …) or array; anything
        // else (FB, JP, …) is a short, unless the user gave it a value (then a resistor)
        wxString prefix;

        for( wxUniChar ch : ref )
        {
            if( !wxIsalpha( ch ) )
                break;

            prefix << ch;
        }

        prefix.MakeUpper();

        SI_LUMPED::KIND kind = SI_LUMPED::KIND::R;
        std::string     label = "series " + ref.ToStdString();
        auto            over = m_setup.seriesValues.find( ref );
        const wxString  libItem = part.part->GetFPID().GetLibItemName();

        if( prefix == wxS( "C" ) )
        {
            kind = SI_LUMPED::KIND::C;
        }
        else if( prefix == wxS( "L" ) )
        {
            kind = SI_LUMPED::KIND::L;
        }
        else if( !prefix.StartsWith( wxS( "R" ) ) && !libItem.StartsWith( wxS( "R_Array_" ) )
                 && over == m_setup.seriesValues.end() )
        {
            m_result.warnings.push_back( wxString::Format( _( "%s treated as a short." ), ref ) );
            c.lumped.push_back( { SI_LUMPED::KIND::R, a->second, b->second, 1e-3, label } );
            continue;
        }

        std::optional<double> value;

        if( over != m_setup.seriesValues.end() )
            value = over->second;
        else
            value = SiParseComponentValue( std::string( part.part->GetValue().ToUTF8() ) );

        if( !value || *value < 0 || ( kind != SI_LUMPED::KIND::R && *value == 0 ) )
        {
            m_result.error = wxString::Format( _( "Set a value for %s." ), ref );
            return false;
        }

        if( kind == SI_LUMPED::KIND::R )
            value = std::max( *value, 1e-3 );   // 0 ohm: a short ngspice can solve

        c.lumped.push_back( { kind, a->second, b->second, *value, label } );

        // A series capacitor leaves the far side without a DC path, which ngspice can't solve
        if( kind == SI_LUMPED::KIND::C )
            c.lumped.push_back( { SI_LUMPED::KIND::R, a->second, b->second, 1e9, label + " DC path" } );
    }

    return true;
}


double CIRCUIT_BUILDER::tStop() const
{
    // The edge (delay t_r, then t_r), then eight passes of the whole net
    return std::max( 5e-9, m_setup.tr + 2 * m_setup.tr + 8 * m_sumTd );
}


void CIRCUIT_BUILDER::finish()
{
    SI_CIRCUIT& c = m_result.circuit;

    c.title = "kicad-custom SI reflection: " + m_setup.net.ToStdString() + ( m_setup.diffPair ? " (pair)" : "" );
    c.tStop = tStop();
    c.tStep = m_setup.tr / 20;

    SiLumpShortLines( c, m_setup.tr / 10 );
}


SI_BUILD_RESULT CIRCUIT_BUILDER::Build()
{
    m_side = SiSideNets( m_board, m_chain, m_setup.net );
    m_result.warnings = m_topo.warnings;

    addNodes();

    if( !checkEndpoints() )
    {
        m_result.circuit = SI_CIRCUIT();
        return std::move( m_result );
    }

    addVias();

    if( !addEdges() || !addSeriesParts() || !addEndpoints() )
    {
        m_result.circuit = SI_CIRCUIT();
        return std::move( m_result );
    }

    finish();
    return std::move( m_result );
}

} // namespace


SI_BUILD_RESULT SiBuildCircuit( const BOARD& aBoard, const SI_TOPOLOGY& aTopology, const SI_CHAIN& aChain,
                                const SI_SETUP& aSetup, const SI_LINE_PARAMS_SOURCE& aParams,
                                const SI_IBIS_PROVIDER* aIbis )
{
    CIRCUIT_BUILDER builder( aBoard, aTopology, aChain, aSetup, aParams, aIbis );
    return builder.Build();
}
