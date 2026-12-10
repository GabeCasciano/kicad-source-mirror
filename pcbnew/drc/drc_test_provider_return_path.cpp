/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 3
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

#include <atomic>
#include <cmath>
#include <map>
#include <optional>
#include <tuple>

#include <board.h>
#include <board_design_settings.h>
#include <connectivity/connectivity_data.h>
#include <convert_basic_shapes_to_polygon.h>
#include <drc/drc_engine.h>
#include <drc/drc_item.h>
#include <drc/drc_return_path.h>
#include <drc/drc_rule.h>
#include <drc/drc_test_provider.h>
#include <footprint.h>
#include <impedance/board_impedance.h>
#include <pad.h>
#include <pcb_marker.h>
#include <pcb_shape.h>
#include <pcb_track.h>
#include <thread_pool.h>
#include <zone.h>


/*
    kicad-custom: return-path (reference-plane) test.  Runs only where a custom rule has a
    return_path constraint, so boards without one get no new markers.

    Errors generated:
    - DRCE_RETURN_PATH_GAP:       a track or arc (plus a margin, default 3 x the dielectric
                                  height h) is not over the fill of its reference plane(s).
    - DRCE_RETURN_PATH_STITCHING: with stitch_distance, a via or TH pad where the net changes
                                  layer and its nearest plane changes has no stitching via
                                  (same plane net) or capacitor (different plane nets) nearby.
*/

class DRC_TEST_PROVIDER_RETURN_PATH : public DRC_TEST_PROVIDER
{
public:
    DRC_TEST_PROVIDER_RETURN_PATH()
    {}

    virtual ~DRC_TEST_PROVIDER_RETURN_PATH() = default;

    virtual bool Run() override;

    virtual const wxString GetName() const override { return wxT( "return_path" ); };

private:
    /// Both read h and the tuning-profile references through aImpedance, the impedance panel's
    /// adapter, so the DRC and the panel agree.
    bool checkCoverage( const BOARD_IMPEDANCE& aImpedance );
    bool checkStitching( const BOARD_IMPEDANCE& aImpedance );

    /// The full return_path constraint (with its options) of the rule that applies to aItem on
    /// aLayer, or nothing if no custom rule applies or its severity is ignore.
    std::optional<DRC_CONSTRAINT> returnPathConstraint( const BOARD_ITEM* aItem, PCB_LAYER_ID aLayer );

    /// A gap marker for a whole track (no usable reference plane).
    void reportWholeTrack( PCB_TRACK* aTrack, const DRC_CONSTRAINT& aConstraint, const wxString& aWhy );

    wxString layerName( PCB_LAYER_ID aLayer ) const { return m_board->GetLayerName( aLayer ); }
};


std::optional<DRC_CONSTRAINT> DRC_TEST_PROVIDER_RETURN_PATH::returnPathConstraint( const BOARD_ITEM* aItem,
                                                                                   PCB_LAYER_ID aLayer )
{
    DRC_CONSTRAINT c = m_drcEngine->EvalRules( RETURN_PATH_CONSTRAINT, aItem, nullptr, aLayer );
    DRC_RULE*      rule = c.GetParentRule();

    if( !rule || rule->IsImplicit() || c.GetSeverity() == RPT_SEVERITY_IGNORE )
        return std::nullopt;

    // EvalRules() returns min/opt/max only; the options live on the rule's own constraint.
    return rule->FindConstraint( RETURN_PATH_CONSTRAINT );
}


void DRC_TEST_PROVIDER_RETURN_PATH::reportWholeTrack( PCB_TRACK* aTrack, const DRC_CONSTRAINT& aConstraint,
                                                      const wxString& aWhy )
{
    if( m_drcEngine->IsErrorLimitExceeded( DRCE_RETURN_PATH_GAP ) )
        return;

    std::shared_ptr<DRC_ITEM> drcItem = DRC_ITEM::Create( DRCE_RETURN_PATH_GAP );
    drcItem->SetErrorDetail( wxString::Format( wxS( "(%s; %s)" ), aConstraint.GetName(), aWhy ) );
    drcItem->SetItems( aTrack );
    drcItem->SetViolatingRule( aConstraint.GetParentRule() );

    reportViolation( drcItem, aTrack->GetFocusPosition(), aTrack->GetLayer() );
}


bool DRC_TEST_PROVIDER_RETURN_PATH::Run()
{
    m_board = m_drcEngine->GetBoard();

    if( !m_drcEngine->HasRulesForConstraintType( RETURN_PATH_CONSTRAINT ) )
    {
        REPORT_AUX( wxT( "No return_path constraints found. Tests not run." ) );
        return true;        // continue with other tests
    }

    if( m_drcEngine->IsErrorLimitExceeded( DRCE_RETURN_PATH_GAP )
        && m_drcEngine->IsErrorLimitExceeded( DRCE_RETURN_PATH_STITCHING ) )
    {
        REPORT_AUX( wxT( "Return path violations ignored. Tests not run." ) );
        return true;        // continue with other tests
    }

    if( !reportPhase( _( "Checking return paths..." ) ) )
        return false;       // DRC cancelled

    // One snapshot of the stackup and the tuning profiles for the whole run
    const BOARD_IMPEDANCE impedance( *m_board );

    if( !m_drcEngine->IsErrorLimitExceeded( DRCE_RETURN_PATH_GAP ) && !checkCoverage( impedance ) )
        return false;

    if( !m_drcEngine->IsErrorLimitExceeded( DRCE_RETURN_PATH_STITCHING ) && !checkStitching( impedance ) )
        return false;

    return !m_drcEngine->IsCancelled();
}


bool DRC_TEST_PROVIDER_RETURN_PATH::checkCoverage( const BOARD_IMPEDANCE& aImpedance )
{
    using namespace RETURN_PATH;

    const int maxError = m_board->GetDesignSettings().m_MaxError;

    // An own-net via or PTH pad crossing a reference plane: its antipad is not a gap.  The
    // stitching check covers what happens to the return current there.
    struct DISC
    {
        VECTOR2I m_Center;
        int      m_Radius;
    };

    struct JOB
    {
        PCB_TRACK*     m_Track;
        PCB_LAYER_ID   m_Layer;
        PCB_LAYER_ID   m_Ref;
        DRC_CONSTRAINT m_Constraint;
        int            m_H;
        int            m_Margin;
        size_t         m_Plane;
        size_t         m_Discs;
        SHAPE_POLY_SET m_Uncovered;
    };

    using PLANE_KEY = std::pair<PCB_LAYER_ID, wxString>;            // ref layer, net pattern
    using DISC_KEY = std::tuple<int, PCB_LAYER_ID, wxString>;       // net, ref layer, net pattern

    std::vector<JOB>                              jobs;
    std::map<PLANE_KEY, size_t>                   planeIndex;
    std::vector<PLANE_KEY>                        planeKeys;
    std::map<DISC_KEY, size_t>                    discIndex;
    std::vector<std::vector<DISC>>                discSets;

    auto clearance =
            [&]( DRC_CONSTRAINT_T aType, const BOARD_ITEM* a, const BOARD_ITEM* b, PCB_LAYER_ID aLayer )
            {
                DRC_CONSTRAINT c = m_drcEngine->EvalRules( aType, a, b, aLayer );
                return c.IsNull() ? 0 : std::max( 0, c.GetValue().Min() );
            };

    auto buildDiscs =
            [&]( int aNet, PCB_LAYER_ID aRef, const wxString& aPattern )
            {
                std::vector<DISC> discs;

                if( aNet <= 0 )
                    return discs;

                // Same sizes as the zone filler's knockout (pad or via shape + clearance where
                // flashed, hole + hole clearance everywhere).
                auto addDisc =
                        [&]( const BOARD_CONNECTED_ITEM* aItem, int aPadRadius, int aDrillRadius, bool aFlashed )
                        {
                            const ZONE* zone = ReferenceZoneAt( *m_board, aRef, aItem->GetPosition(), aPattern );

                            if( !zone )
                                return;

                            int gap = std::max( clearance( PHYSICAL_CLEARANCE_CONSTRAINT, zone, aItem, aRef ),
                                                clearance( CLEARANCE_CONSTRAINT, zone, aItem, aRef ) );
                            int holeGap = std::max( { gap,
                                                      clearance( PHYSICAL_HOLE_CLEARANCE_CONSTRAINT, zone, aItem, aRef ),
                                                      clearance( HOLE_CLEARANCE_CONSTRAINT, zone, aItem, aRef ) } );
                            int radius = aDrillRadius + holeGap;

                            if( aFlashed )
                                radius = std::max( radius, aPadRadius + gap );

                            discs.push_back( { aItem->GetPosition(), radius } );
                        };

                for( PCB_TRACK* track : m_board->Tracks() )
                {
                    if( track->Type() != PCB_VIA_T || track->GetNetCode() != aNet || !track->IsOnLayer( aRef ) )
                        continue;

                    PCB_VIA* via = static_cast<PCB_VIA*>( track );
                    addDisc( via, via->GetWidth( aRef ) / 2, via->GetDrillValue() / 2, via->FlashLayer( aRef ) );
                }

                for( FOOTPRINT* footprint : m_board->Footprints() )
                {
                    for( PAD* pad : footprint->Pads() )
                    {
                        if( pad->GetNetCode() != aNet || pad->GetAttribute() != PAD_ATTRIB::PTH
                            || !pad->HasHole() || !pad->IsOnLayer( aRef ) )
                        {
                            continue;
                        }

                        VECTOR2I drill = pad->GetDrillSize();
                        addDisc( pad, pad->GetBoundingRadius(), std::max( drill.x, drill.y ) / 2,
                                 pad->FlashLayer( aRef ) );
                    }
                }

                return discs;
            };

    // 1. Gather (single thread: rule evaluation, reference resolution, shared caches)
    for( PCB_TRACK* track : m_board->Tracks() )
    {
        if( m_drcEngine->IsErrorLimitExceeded( DRCE_RETURN_PATH_GAP ) )
            break;

        if( track->Type() != PCB_TRACE_T && track->Type() != PCB_ARC_T )
            continue;

        PCB_LAYER_ID layer = track->GetLayer();

        if( !IsCopperLayer( layer ) || !m_board->IsLayerEnabled( layer ) )
            continue;

        std::optional<DRC_CONSTRAINT> rc = returnPathConstraint( track, layer );

        if( !rc )
            continue;

        std::vector<PCB_LAYER_ID> refs = ResolveReferences( aImpedance, *m_board, *track, layer,
                                                            rc->m_ReferenceLayers );

        if( refs.empty() )
        {
            reportWholeTrack( track, *rc, _( "no reference plane above or below" ) );
            continue;
        }

        for( PCB_LAYER_ID ref : refs )
        {
            if( !m_board->IsLayerEnabled( ref ) )
            {
                reportWholeTrack( track, *rc, wxString::Format( _( "reference layer %s is not enabled" ),
                                                                layerName( ref ) ) );
                continue;
            }

            JOB job;
            job.m_Track = track;
            job.m_Layer = layer;
            job.m_Ref = ref;
            job.m_Constraint = *rc;
            job.m_H = aImpedance.GetDielectricHeight( layer, ref );
            job.m_Margin = rc->m_ReturnMargin >= 0 ? rc->m_ReturnMargin
                                                   : KiROUND( rc->m_ReturnMarginFactor * job.m_H );

            PLANE_KEY planeKey( ref, rc->m_ReferenceNet );
            auto      planeIt = planeIndex.find( planeKey );

            if( planeIt == planeIndex.end() )
            {
                planeIt = planeIndex.emplace( planeKey, planeKeys.size() ).first;
                planeKeys.push_back( planeKey );
            }

            job.m_Plane = planeIt->second;

            DISC_KEY discKey( track->GetNetCode(), ref, rc->m_ReferenceNet );
            auto     discIt = discIndex.find( discKey );

            if( discIt == discIndex.end() )
            {
                discIt = discIndex.emplace( discKey, discSets.size() ).first;
                discSets.push_back( buildDiscs( track->GetNetCode(), ref, rc->m_ReferenceNet ) );
            }

            job.m_Discs = discIt->second;
            jobs.push_back( std::move( job ) );
        }
    }

    if( jobs.empty() || m_drcEngine->IsErrorLimitExceeded( DRCE_RETURN_PATH_GAP ) )
        return !m_drcEngine->IsCancelled();

    // 2. Reference planes, built once and read-only from here on
    std::vector<std::unique_ptr<REFERENCE_PLANE>> planes;

    for( const PLANE_KEY& key : planeKeys )
        planes.push_back( std::make_unique<REFERENCE_PLANE>( *m_board, key.first, key.second ) );

    // 3. Coverage per (track, reference), in parallel
    std::atomic<size_t> done( 0 );

    auto checkJob =
            [&]( size_t aIdx )
            {
                JOB& job = jobs[aIdx];

                if( !m_drcEngine->IsCancelled() )
                {
                    SHAPE_POLY_SET copper;
                    SHAPE_POLY_SET required;

                    job.m_Track->TransformShapeToPolygon( copper, job.m_Layer, 0, maxError, ERROR_INSIDE );
                    job.m_Track->TransformShapeToPolygon( required, job.m_Layer, job.m_Margin, maxError,
                                                          ERROR_INSIDE );

                    BOX2I          box = required.BBox();
                    SHAPE_POLY_SET exempt;

                    for( const DISC& disc : discSets[job.m_Discs] )
                    {
                        // a little slack for the filler's extra margin and arc approximation
                        int   radius = disc.m_Radius + job.m_Margin + 2 * maxError;
                        BOX2I discBox( disc.m_Center - VECTOR2I( radius, radius ),
                                       VECTOR2I( 2 * radius, 2 * radius ) );

                        if( discBox.Intersects( box ) )
                            TransformCircleToPolygon( exempt, disc.m_Center, radius, maxError, ERROR_OUTSIDE );
                    }

                    if( !exempt.IsEmpty() )
                    {
                        required.ClearArcs();
                        required.BooleanSubtract( exempt );
                    }

                    job.m_Uncovered = UncoveredRegion( copper, required, *planes[job.m_Plane] );
                }

                done.fetch_add( 1 );
            };

    thread_pool& tp = GetKiCadThreadPool();
    auto         futures = tp.submit_loop( 0, jobs.size(), checkJob );

    while( done < jobs.size() )
    {
        reportProgress( done, jobs.size() );

        if( m_drcEngine->IsCancelled() )
            break;

        futures.wait_for( std::chrono::milliseconds( 250 ) );
    }

    futures.wait();

    if( m_drcEngine->IsCancelled() )
        return false;

    // 4. Report: one marker per contiguous gap (pieces of one net, signal layer, reference
    //    layer and rule that touch, across tracks)
    struct PIECE
    {
        SHAPE_POLY_SET m_Poly;
        size_t         m_Job;
    };

    using BUCKET_KEY = std::tuple<int, PCB_LAYER_ID, PCB_LAYER_ID, DRC_RULE*>;

    std::map<BUCKET_KEY, std::vector<PIECE>> buckets;

    for( size_t ii = 0; ii < jobs.size(); ++ii )
    {
        const JOB& job = jobs[ii];

        for( const SHAPE_POLY_SET::POLYGON& poly : job.m_Uncovered.CPolygons() )
        {
            PIECE piece;
            piece.m_Poly.AddPolygon( poly );
            piece.m_Job = ii;

            BUCKET_KEY key( job.m_Track->GetNetCode(), job.m_Layer, job.m_Ref, job.m_Constraint.GetParentRule() );
            buckets[key].push_back( std::move( piece ) );
        }
    }

    for( const auto& [key, pieces] : buckets )
    {
        std::vector<SHAPE_POLY_SET> regions;

        for( const PIECE& piece : pieces )
            regions.push_back( piece.m_Poly );

        for( const std::vector<int>& group : GroupTouching( regions ) )
        {
            if( m_drcEngine->IsErrorLimitExceeded( DRCE_RETURN_PATH_GAP ) )
                return true;

            SHAPE_POLY_SET gap;
            RC_ITEM::KIIDS items;

            for( int idx : group )
            {
                gap.Append( pieces[idx].m_Poly );

                const KIID& id = jobs[pieces[idx].m_Job].m_Track->m_Uuid;

                if( std::find( items.begin(), items.end(), id ) == items.end() )
                    items.push_back( id );
            }

            if( group.size() > 1 )
                gap.Simplify();

            const JOB&            job = jobs[pieces[group[0]].m_Job];
            const DRC_CONSTRAINT& rc = job.m_Constraint;
            wxString              plane = rc.m_ReferenceNet.IsEmpty() ? wxString( _( "reference" ) )
                                                                      : rc.m_ReferenceNet;
            wxString              margin;

            if( rc.m_ReturnMargin >= 0 )
            {
                margin = wxString::Format( _( "margin %s" ), MessageTextFromValue( job.m_Margin ) );
            }
            else
            {
                margin = wxString::Format( _( "margin %s = %s x h %s" ), MessageTextFromValue( job.m_Margin ),
                                           wxString::Format( wxS( "%g" ), rc.m_ReturnMarginFactor ),
                                           MessageTextFromValue( job.m_H ) );
            }

            std::shared_ptr<DRC_ITEM> drcItem = DRC_ITEM::Create( DRCE_RETURN_PATH_GAP );
            drcItem->SetErrorDetail( wxString::Format( _( "(%s; %s plane on %s; %s)" ), rc.GetName(), plane,
                                                       layerName( job.m_Ref ), margin ) );
            drcItem->SetItems( items );
            drcItem->SetViolatingRule( rc.GetParentRule() );

            VECTOR2I               pos = gap.BBox().Centre();
            std::vector<PCB_SHAPE> outline;

            for( const SHAPE_POLY_SET::POLYGON& poly : gap.CPolygons() )
            {
                for( const SHAPE_LINE_CHAIN& chain : poly )
                {
                    for( int seg = 0; seg < chain.SegmentCount(); ++seg )
                    {
                        PCB_SHAPE shape( nullptr, SHAPE_T::SEGMENT );
                        shape.SetStart( chain.CSegment( seg ).A );
                        shape.SetEnd( chain.CSegment( seg ).B );
                        outline.push_back( shape );
                    }
                }
            }

            reportViolation( drcItem, pos, job.m_Layer,
                             [&]( PCB_MARKER* aMarker )
                             {
                                 aMarker->SetPath( outline, pos, pos );
                             } );
        }
    }

    return !m_drcEngine->IsCancelled();
}


bool DRC_TEST_PROVIDER_RETURN_PATH::checkStitching( const BOARD_IMPEDANCE& aImpedance )
{
    using namespace RETURN_PATH;

    std::shared_ptr<CONNECTIVITY_DATA> connectivity = m_board->GetConnectivity();

    // Layer-change sites (vias and PTH pads with a net) and stitch candidates: vias and PTH pads
    // per net, and the pads of 2-pad parts per pair of nets.
    std::vector<BOARD_CONNECTED_ITEM*>                         sites;
    std::map<int, std::vector<const BOARD_CONNECTED_ITEM*>>    stitchesByNet;
    std::map<std::pair<int, int>, std::vector<VECTOR2I>>       capPadsByNets;

    auto netPair =
            []( int a, int b )
            {
                return std::make_pair( std::min( a, b ), std::max( a, b ) );
            };

    for( PCB_TRACK* track : m_board->Tracks() )
    {
        if( track->Type() == PCB_VIA_T && track->GetNetCode() > 0 )
        {
            sites.push_back( track );
            stitchesByNet[track->GetNetCode()].push_back( track );
        }
    }

    for( FOOTPRINT* footprint : m_board->Footprints() )
    {
        for( PAD* pad : footprint->Pads() )
        {
            if( pad->GetNetCode() > 0 && pad->GetAttribute() == PAD_ATTRIB::PTH && pad->HasHole() )
            {
                sites.push_back( pad );
                stitchesByNet[pad->GetNetCode()].push_back( pad );
            }
        }

        if( footprint->Pads().size() == 2 )
        {
            PAD* a = footprint->Pads()[0];
            PAD* b = footprint->Pads()[1];

            if( a->GetNetCode() > 0 && b->GetNetCode() > 0 && a->GetNetCode() != b->GetNetCode() )
            {
                std::vector<VECTOR2I>& pads = capPadsByNets[netPair( a->GetNetCode(), b->GetNetCode() )];
                pads.push_back( a->GetPosition() );
                pads.push_back( b->GetPosition() );
            }
        }
    }

    auto within =
            []( const VECTOR2I& a, const VECTOR2I& b, int aDistance )
            {
                return ( b - a ).SquaredEuclideanNorm() <= SEG::Square( aDistance );
            };

    auto netName =
            [&]( int aNet ) -> wxString
            {
                NETINFO_ITEM* net = m_board->FindNet( aNet );
                return net ? net->GetShortNetname() : wxString( wxS( "?" ) );
            };

    // The track on one layer whose rule asks for the smallest stitch distance (first if none do).
    struct LAYER_TRACK
    {
        PCB_TRACK*                    m_Track = nullptr;
        std::optional<DRC_CONSTRAINT> m_Constraint;
    };

    size_t ii = 0;

    for( BOARD_CONNECTED_ITEM* site : sites )
    {
        if( m_drcEngine->IsErrorLimitExceeded( DRCE_RETURN_PATH_STITCHING ) )
            break;

        if( !reportProgress( ii++, sites.size(), 100 ) )
            return false;       // DRC cancelled

        const VECTOR2I                         pos = site->GetPosition();
        std::map<PCB_LAYER_ID, LAYER_TRACK>    byLayer;
        LSET                                   layers;

        for( PCB_TRACK* track : connectivity->GetConnectedTracks( site ) )
        {
            if( ( track->Type() != PCB_TRACE_T && track->Type() != PCB_ARC_T )
                || track->GetNetCode() != site->GetNetCode() || !IsCopperLayer( track->GetLayer() ) )
            {
                continue;
            }

            PCB_LAYER_ID                  layer = track->GetLayer();
            std::optional<DRC_CONSTRAINT> rc = returnPathConstraint( track, layer );
            LAYER_TRACK&                  slot = byLayer[layer];

            if( rc && rc->m_StitchDistance <= 0 )
                rc.reset();

            if( !slot.m_Track
                || ( rc && ( !slot.m_Constraint || rc->m_StitchDistance < slot.m_Constraint->m_StitchDistance ) ) )
            {
                slot.m_Track = track;
                slot.m_Constraint = rc;
            }

            layers.set( layer );
        }

        if( byLayer.size() < 2 )
            continue;

        LSEQ stack = layers.CuStack();

        for( size_t i1 = 0; i1 < stack.size(); ++i1 )
        {
            bool reported = false;

            for( size_t i2 = i1 + 1; i2 < stack.size(); ++i2 )
            {
                PCB_LAYER_ID       l1 = stack[i1];
                PCB_LAYER_ID       l2 = stack[i2];
                const LAYER_TRACK& s1 = byLayer[l1];
                const LAYER_TRACK& s2 = byLayer[l2];

                if( !s1.m_Constraint && !s2.m_Constraint )
                    continue;

                const DRC_CONSTRAINT& rc = ( s1.m_Constraint && ( !s2.m_Constraint
                                                                  || s1.m_Constraint->m_StitchDistance
                                                                             <= s2.m_Constraint->m_StitchDistance ) )
                                                   ? *s1.m_Constraint
                                                   : *s2.m_Constraint;
                const int distance = rc.m_StitchDistance;

                // Each side resolves its references with its own rule's options (or automatically).
                auto reference =
                        [&]( const LAYER_TRACK& aSide, PCB_LAYER_ID aLayer )
                        {
                            LSET explicitRefs = aSide.m_Constraint ? aSide.m_Constraint->m_ReferenceLayers : LSET();

                            return PrimaryReference( aImpedance, aLayer,
                                                     ResolveReferences( aImpedance, *m_board, *aSide.m_Track,
                                                                        aLayer, explicitRefs ) );
                        };

                auto pattern =
                        [&]( const LAYER_TRACK& aSide )
                        {
                            return aSide.m_Constraint ? aSide.m_Constraint->m_ReferenceNet : rc.m_ReferenceNet;
                        };

                PCB_LAYER_ID r1 = reference( s1, l1 );
                PCB_LAYER_ID r2 = reference( s2, l2 );

                if( r1 == UNDEFINED_LAYER || r2 == UNDEFINED_LAYER )
                    continue;   // the gap check reports tracks without a reference

                if( r1 == r2 )
                    continue;   // same plane on both sides

                const ZONE* z1 = ReferenceZoneAt( *m_board, r1, pos, pattern( s1 ) );
                const ZONE* z2 = ReferenceZoneAt( *m_board, r2, pos, pattern( s2 ) );

                if( !z1 || !z2 || z1->GetNetCode() <= 0 || z2->GetNetCode() <= 0 )
                    continue;   // no plane at the via: the gap check covers it

                int      n1 = z1->GetNetCode();
                int      n2 = z2->GetNetCode();
                wxString msg;

                if( n1 == n2 )
                {
                    std::optional<int64_t> nearest;
                    bool                   found = false;

                    for( const BOARD_CONNECTED_ITEM* stitch : stitchesByNet[n1] )
                    {
                        // The site itself counts: a plane-net via joins its own planes.
                        if( !stitch->IsOnLayer( r1 ) || !stitch->IsOnLayer( r2 ) )
                            continue;

                        int64_t d2 = ( stitch->GetPosition() - pos ).SquaredEuclideanNorm();

                        if( !nearest || d2 < *nearest )
                            nearest = d2;

                        if( within( pos, stitch->GetPosition(), distance ) )
                        {
                            found = true;
                            break;
                        }
                    }

                    if( found )
                        continue;

                    msg = wxString::Format( _( "(%s; no %s via joining %s and %s within %s" ), rc.GetName(),
                                            netName( n1 ), layerName( r1 ), layerName( r2 ),
                                            MessageTextFromValue( distance ) );

                    if( nearest )
                    {
                        msg += wxString::Format( _( "; nearest %s" ),
                                                 MessageTextFromValue( KiROUND( std::sqrt( (double) *nearest ) ) ) );
                    }

                    msg += wxS( ")" );
                }
                else
                {
                    bool found = false;

                    for( const VECTOR2I& padPos : capPadsByNets[netPair( n1, n2 )] )
                    {
                        if( within( pos, padPos, distance ) )
                        {
                            found = true;
                            break;
                        }
                    }

                    if( found )
                        continue;

                    msg = wxString::Format( _( "(%s; planes change from %s to %s; no capacitor within %s)" ),
                                            rc.GetName(), netName( n1 ), netName( n2 ),
                                            MessageTextFromValue( distance ) );
                }

                std::shared_ptr<DRC_ITEM> drcItem = DRC_ITEM::Create( DRCE_RETURN_PATH_STITCHING );
                drcItem->SetErrorDetail( msg );
                drcItem->SetItems( site, s1.m_Track, s2.m_Track );
                drcItem->SetViolatingRule( rc.GetParentRule() );

                reportViolation( drcItem, pos, l1 );
                reported = true;
                break;
            }

            if( reported )
                break;      // first failing pair per via or pad
        }
    }

    return !m_drcEngine->IsCancelled();
}


namespace detail
{
static DRC_REGISTER_TEST_PROVIDER<DRC_TEST_PROVIDER_RETURN_PATH> dummy;
}
