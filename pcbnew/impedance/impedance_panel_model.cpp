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

#include <impedance/impedance_panel_model.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <set>

#include <wx/intl.h>

#include <board.h>
#include <lset.h>
#include <netclass.h>
#include <project.h>
#include <project/net_settings.h>
#include <project/project_file.h>


namespace
{

const wxString NONE_TEXT = wxString::FromUTF8( "\xE2\x80\x94" );   // —


wxString formatMm( int aNm )
{
    return wxString::Format( wxS( "%.3f" ), aNm / 1e6 );
}


DELAY_PROFILE_TRACK_PROPAGATION_ENTRY* findEntry( TUNING_PROFILE& aProfile, PCB_LAYER_ID aLayer )
{
    for( DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& entry : aProfile.m_TrackPropagationEntries )
    {
        if( entry.GetSignalLayer() == aLayer )
            return &entry;
    }

    return nullptr;
}


void syncMap( TUNING_PROFILE& aProfile )
{
    aProfile.m_TrackPropagationEntriesMap.clear();

    for( const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& entry : aProfile.m_TrackPropagationEntries )
        aProfile.m_TrackPropagationEntriesMap[entry.GetSignalLayer()] = entry;
}


DELAY_PROFILE_TRACK_PROPAGATION_ENTRY defaultEntry( const BOARD_IMPEDANCE& aImpedance, const TUNING_PROFILE& aProfile,
                                                    PCB_LAYER_ID aLayer )
{
    const REFERENCE_LAYERS refs = aImpedance.GetReferenceLayers( aLayer );

    DELAY_PROFILE_TRACK_PROPAGATION_ENTRY entry;
    entry.SetSignalLayer( aLayer );
    entry.SetTopReferenceLayer( refs.first );
    entry.SetBottomReferenceLayer( refs.second );
    entry.SetEnableTimeDomainTuning( aProfile.m_EnableTimeDomainTuning );
    return entry;
}

} // namespace


wxString ImpedanceStatusText( IMPEDANCE_ROW_STATUS aStatus )
{
    switch( aStatus )
    {
    case IMPEDANCE_ROW_STATUS::OK:               return wxString::FromUTF8( "\xE2\x9C\x93" );
    case IMPEDANCE_ROW_STATUS::EDITED_OUTSIDE:   return wxString::FromUTF8( "\xE2\x9A\xA0 " ) + _( "edited" );
    case IMPEDANCE_ROW_STATUS::AT_MINIMUM:       return wxString::FromUTF8( "\xE2\x9A\xA0 " ) + _( "min" );
    case IMPEDANCE_ROW_STATUS::STALE:            return wxString::FromUTF8( "\xE2\x9A\xA0 " ) + _( "stale" );
    case IMPEDANCE_ROW_STATUS::OUT_OF_TOLERANCE: return wxString::FromUTF8( "\xE2\x9C\x97 " ) + _( "tol" );
    case IMPEDANCE_ROW_STATUS::CANT_MEET:        return wxString::FromUTF8( "\xE2\x9C\x97 " ) + _( "min" );
    case IMPEDANCE_ROW_STATUS::INVALID:          return wxString::FromUTF8( "\xE2\x9C\x97" );
    }

    return wxEmptyString;
}


wxString ImpedanceStatusDescription( IMPEDANCE_ROW_STATUS aStatus )
{
    switch( aStatus )
    {
    case IMPEDANCE_ROW_STATUS::OK:               return _( "Within tolerance" );
    case IMPEDANCE_ROW_STATUS::EDITED_OUTSIDE:   return _( "Edited outside the panel" );
    case IMPEDANCE_ROW_STATUS::AT_MINIMUM:       return _( "At minimum width" );
    case IMPEDANCE_ROW_STATUS::STALE:            return _( "Stale" );
    case IMPEDANCE_ROW_STATUS::OUT_OF_TOLERANCE: return _( "Out of tolerance" );
    case IMPEDANCE_ROW_STATUS::CANT_MEET:        return _( "Can't meet target" );
    case IMPEDANCE_ROW_STATUS::INVALID:          return _( "Can't analyse" );
    }

    return wxEmptyString;
}


wxString ImpedanceModelText( IMPEDANCE_MODEL aModel )
{
    switch( aModel )
    {
    case IMPEDANCE_MODEL::NONE:                return NONE_TEXT;
    case IMPEDANCE_MODEL::MICROSTRIP:          return wxString::FromUTF8( "\xC2\xB5strip" );
    case IMPEDANCE_MODEL::COATED_MICROSTRIP:   return wxString::FromUTF8( "coated \xC2\xB5s" );
    case IMPEDANCE_MODEL::EMBEDDED_MICROSTRIP: return wxString::FromUTF8( "embedded \xC2\xB5s" );
    case IMPEDANCE_MODEL::STRIPLINE:           return wxS( "stripline" );
    case IMPEDANCE_MODEL::OFFSET_STRIPLINE:    return wxS( "offset stripline" );
    }

    return NONE_TEXT;
}


IMPEDANCE_PANEL_MODEL::IMPEDANCE_PANEL_MODEL( BOARD& aBoard ) :
        m_board( aBoard )
{
}


PROJECT_FILE* IMPEDANCE_PANEL_MODEL::projectFile() const
{
    PROJECT* project = m_board.GetProject();
    return project ? &project->GetProjectFile() : nullptr;
}


TUNING_PROFILES* IMPEDANCE_PANEL_MODEL::profiles() const
{
    PROJECT_FILE* file = projectFile();
    return file ? file->TuningProfileParameters().get() : nullptr;
}


IMPEDANCE_PROJECT_DATA* IMPEDANCE_PANEL_MODEL::data() const
{
    PROJECT_FILE* file = projectFile();
    return file ? &file->m_ImpedanceData : nullptr;
}


TUNING_PROFILE* IMPEDANCE_PANEL_MODEL::findProfile( const wxString& aName ) const
{
    TUNING_PROFILES* all = profiles();

    if( !all || aName.IsEmpty() )
        return nullptr;

    for( const TUNING_PROFILE& profile : all->GetTuningProfiles() )
    {
        // GetTuningProfile() hands out a shared null profile for unknown names: only call it
        // for a name that exists
        if( profile.m_ProfileName == aName )
            return &all->GetTuningProfile( aName );
    }

    return nullptr;
}


bool IMPEDANCE_PANEL_MODEL::needsSolve( const wxString& aProfile )
{
    IMPEDANCE_PROJECT_DATA* d = data();
    IMPEDANCE_PROFILE_DATA* p = d ? d->Find( aProfile ) : nullptr;

    if( !p || !p->Auto )
        return false;

    // Until a solve is applied, the next recompute (board load, Board Setup) re-plans the profile:
    // the panel's own solve can be dropped
    p->StackupFingerprint.clear();
    return true;
}


IMPEDANCE_PROFILE_DATA& IMPEDANCE_PANEL_MODEL::manage( const wxString& aProfile )
{
    return data()->Ensure( aProfile, false );
}


std::vector<wxString> IMPEDANCE_PANEL_MODEL::linkedNetclasses( const wxString& aProfile ) const
{
    std::set<wxString> names;
    PROJECT_FILE*      file = projectFile();

    if( !file || !file->NetSettings() )
        return {};

    const std::shared_ptr<NET_SETTINGS>& netSettings = file->NetSettings();

    auto check = [&]( const std::shared_ptr<NETCLASS>& aNetclass )
    {
        if( aNetclass && aNetclass->HasTuningProfile() && aNetclass->GetTuningProfile() == aProfile )
            names.insert( aNetclass->GetName() );
    };

    check( netSettings->GetDefaultNetclass() );

    for( const auto& [name, netclass] : netSettings->GetNetclasses() )
        check( netclass );

    return std::vector<wxString>( names.begin(), names.end() );
}


wxString IMPEDANCE_PANEL_MODEL::layerName( PCB_LAYER_ID aLayer ) const
{
    return m_board.GetLayerName( aLayer );
}


std::vector<wxString> IMPEDANCE_PANEL_MODEL::ProfileNames() const
{
    std::vector<wxString> names;

    if( TUNING_PROFILES* all = profiles() )
    {
        for( const TUNING_PROFILE& profile : all->GetTuningProfiles() )
            names.push_back( profile.m_ProfileName );
    }

    return names;
}


IMPEDANCE_PROFILE_VIEW IMPEDANCE_PANEL_MODEL::View( const wxString&                             aProfile,
                                                    const std::vector<IMPEDANCE_ROW_SOLUTION>& aLatest ) const
{
    IMPEDANCE_PROFILE_VIEW view;
    view.Name = aProfile;

    const TUNING_PROFILE* profile = findProfile( aProfile );

    if( !profile )
        return view;

    const IMPEDANCE_PROJECT_DATA* d = data();
    const IMPEDANCE_PROFILE_DATA* managed = d ? d->Find( aProfile ) : nullptr;
    const BOARD_IMPEDANCE         impedance( m_board );

    view.Differential = profile->m_Type == TUNING_PROFILE::PROFILE_TYPE::DIFFERENTIAL;
    view.Target = profile->m_TargetImpedance;
    view.Managed = managed != nullptr;
    view.Auto = managed && managed->Auto;
    view.TolerancePct = managed ? managed->TolerancePct : 10.0;
    view.Netclasses = linkedNetclasses( aProfile );
    view.CanDelete = view.Netclasses.empty();

    for( const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& entry : profile->m_TrackPropagationEntries )
    {
        IMPEDANCE_ROW_VIEW row;
        row.Layer = entry.GetSignalLayer();
        row.LayerName = layerName( row.Layer );
        row.TopRef = entry.GetTopReferenceLayer() == UNDEFINED_LAYER ? NONE_TEXT
                                                                    : layerName( entry.GetTopReferenceLayer() );
        row.BottomRef = entry.GetBottomReferenceLayer() == UNDEFINED_LAYER
                                ? NONE_TEXT
                                : layerName( entry.GetBottomReferenceLayer() );
        row.Width = entry.GetWidth();
        row.Gap = entry.GetDiffPairGap();

        REFERENCE_LAYERS refs{ entry.GetTopReferenceLayer(), entry.GetBottomReferenceLayer() };

        if( refs.first == UNDEFINED_LAYER && refs.second == UNDEFINED_LAYER )
            refs = impedance.GetReferenceLayers( row.Layer );

        row.Model = ImpedanceModelText( impedance.GetModel( row.Layer, refs ) );

        if( managed )
        {
            if( const IMPEDANCE_ROW_DATA* rowData = managed->FindRow( LSET::Name( row.Layer ) ) )
            {
                row.WidthLocked = rowData->WidthLocked;
                row.GapLocked = rowData->GapLocked;
            }
        }

        auto solved = std::find_if( aLatest.begin(), aLatest.end(),
                                    [&]( const IMPEDANCE_ROW_SOLUTION& s )
                                    {
                                        return s.Profile == aProfile && s.Layer == row.Layer;
                                    } );

        if( solved != aLatest.end() )
        {
            row.Status = solved->Status;
            row.Impedance = solved->Impedance;

            if( solved->Delay > 0 )
                row.DelayPsPerMm = solved->Delay / 1e6;   // as/mm → ps/mm

            row.StatusText = ImpedanceStatusText( row.Status );
            row.Tooltip = ImpedanceStatusDescription( row.Status );

            if( !solved->Message.IsEmpty() )
                row.Tooltip += wxS( ": " ) + solved->Message;

            view.Worst = std::max( view.Worst, row.Status );
        }
        else
        {
            row.StatusText = wxString::FromUTF8( "\xE2\x80\xA6" );   // …
            row.Tooltip = _( "Computing" );
        }

        view.Rows.push_back( row );
    }

    std::stable_sort( view.Rows.begin(), view.Rows.end(),
                      [&]( const IMPEDANCE_ROW_VIEW& a, const IMPEDANCE_ROW_VIEW& b )
                      {
                          const int ia = impedance.CopperIndex( a.Layer );
                          const int ib = impedance.CopperIndex( b.Layer );

                          // Layers the board doesn't have go last
                          return ( ia < 0 ? INT_MAX : ia ) < ( ib < 0 ? INT_MAX : ib );
                      } );

    return view;
}


bool IMPEDANCE_PANEL_MODEL::AddProfile( const wxString& aName, TUNING_PROFILE::PROFILE_TYPE aType, double aTarget )
{
    const wxString   name = wxString( aName ).Trim( true ).Trim( false );
    TUNING_PROFILES* all = profiles();

    if( !all || !data() || name.IsEmpty() || findProfile( name ) )
        return false;

    const BOARD_IMPEDANCE impedance( m_board );

    TUNING_PROFILE profile;
    profile.m_ProfileName = name;
    profile.m_Type = aType;
    profile.m_TargetImpedance = aTarget;
    profile.m_EnableTimeDomainTuning = false;
    profile.m_ViaPropagationDelay = 0;

    for( int i = 0; i < impedance.CopperLayerCount(); ++i )
        profile.m_TrackPropagationEntries.push_back( defaultEntry( impedance, profile, impedance.CopperLayer( i ) ) );

    syncMap( profile );
    all->AddTuningProfile( std::move( profile ) );

    IMPEDANCE_PROFILE_DATA& managed = data()->Ensure( name, true );
    managed.Auto = true;
    managed.TolerancePct = 10.0;
    return true;
}


bool IMPEDANCE_PANEL_MODEL::DuplicateProfile( const wxString& aFrom, const wxString& aName )
{
    const wxString   name = wxString( aName ).Trim( true ).Trim( false );
    TUNING_PROFILES* all = profiles();
    TUNING_PROFILE*  source = findProfile( aFrom );

    if( !all || !data() || !source || name.IsEmpty() || findProfile( name ) )
        return false;

    TUNING_PROFILE copy = *source;
    copy.m_ProfileName = name;
    syncMap( copy );

    // A copy of a stock profile is managed but, like its source, not recomputed
    IMPEDANCE_PROFILE_DATA copyData;

    if( const IMPEDANCE_PROFILE_DATA* sourceData = data()->Find( aFrom ) )
    {
        copyData = *sourceData;
    }
    else
    {
        copyData.Auto = false;
    }

    copyData.Name = name;
    copyData.StackupFingerprint.clear();

    for( IMPEDANCE_ROW_DATA& row : copyData.Rows )
    {
        row.LastWidth.reset();
        row.LastGap.reset();
    }

    // The copy's unlocked values are the solver's (as SetAuto adopts them), not "edited outside"
    if( copyData.Auto )
    {
        const bool differential = copy.m_Type == TUNING_PROFILE::PROFILE_TYPE::DIFFERENTIAL;

        for( const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& entry : copy.m_TrackPropagationEntries )
        {
            IMPEDANCE_ROW_DATA& row = copyData.EnsureRow( LSET::Name( entry.GetSignalLayer() ) );

            if( !row.WidthLocked )
                row.LastWidth = entry.GetWidth();

            if( differential && !row.GapLocked )
                row.LastGap = entry.GetDiffPairGap();
        }
    }

    all->AddTuningProfile( std::move( copy ) );
    data()->Ensure( name, copyData.Auto ) = copyData;
    return copyData.Auto;
}


bool IMPEDANCE_PANEL_MODEL::DeleteProfile( const wxString& aName )
{
    TUNING_PROFILES* all = profiles();

    if( !all || !findProfile( aName ) || !linkedNetclasses( aName ).empty() )
        return false;

    std::vector<TUNING_PROFILE> kept;
    std::set<wxString>          names;

    for( const TUNING_PROFILE& profile : all->GetTuningProfiles() )
    {
        if( profile.m_ProfileName != aName )
        {
            kept.push_back( profile );
            names.insert( profile.m_ProfileName );
        }
    }

    all->ClearTuningProfiles();

    for( TUNING_PROFILE& profile : kept )
        all->AddTuningProfile( std::move( profile ) );

    if( IMPEDANCE_PROJECT_DATA* d = data() )
    {
        // Only this profile's entry: orphans of other profiles are the recompute's business
        std::erase_if( d->Profiles, [&]( const IMPEDANCE_PROFILE_DATA& p ) { return p.Name == aName; } );
    }

    return true;
}


bool IMPEDANCE_PANEL_MODEL::SetType( const wxString& aProfile, TUNING_PROFILE::PROFILE_TYPE aType )
{
    TUNING_PROFILE* profile = findProfile( aProfile );

    if( !profile || !data() )
        return false;

    profile->m_Type = aType;
    manage( aProfile );
    return needsSolve( aProfile );
}


bool IMPEDANCE_PANEL_MODEL::SetTarget( const wxString& aProfile, double aOhms )
{
    TUNING_PROFILE* profile = findProfile( aProfile );

    if( !profile || !data() )
        return false;

    profile->m_TargetImpedance = aOhms;
    manage( aProfile );
    return needsSolve( aProfile );
}


bool IMPEDANCE_PANEL_MODEL::SetTolerance( const wxString& aProfile, double aPct )
{
    if( !findProfile( aProfile ) || !data() )
        return false;

    manage( aProfile ).TolerancePct = std::clamp( std::isfinite( aPct ) ? aPct : 10.0,
                                                  IMPEDANCE_PROJECT_DATA::MIN_TOLERANCE_PCT,
                                                  IMPEDANCE_PROJECT_DATA::MAX_TOLERANCE_PCT );
    return false;
}


bool IMPEDANCE_PANEL_MODEL::SetAuto( const wxString& aProfile, bool aAuto )
{
    TUNING_PROFILE* profile = findProfile( aProfile );

    if( !profile || !data() )
        return false;

    IMPEDANCE_PROFILE_DATA& managed = manage( aProfile );
    managed.Auto = aAuto;

    if( aAuto )
    {
        // Adopt the current values as the solver's, unlocked: the next solve replaces them
        const bool differential = profile->m_Type == TUNING_PROFILE::PROFILE_TYPE::DIFFERENTIAL;

        for( const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& entry : profile->m_TrackPropagationEntries )
        {
            IMPEDANCE_ROW_DATA& row = managed.EnsureRow( LSET::Name( entry.GetSignalLayer() ) );
            row.WidthLocked = false;
            row.GapLocked = false;
            row.LastWidth = entry.GetWidth();

            if( differential )
                row.LastGap = entry.GetDiffPairGap();
        }

        managed.StackupFingerprint.clear();
    }

    return aAuto;
}


bool IMPEDANCE_PANEL_MODEL::SetWidth( const wxString& aProfile, PCB_LAYER_ID aLayer, int aWidth )
{
    TUNING_PROFILE*                        profile = findProfile( aProfile );
    DELAY_PROFILE_TRACK_PROPAGATION_ENTRY* entry = profile ? findEntry( *profile, aLayer ) : nullptr;

    if( !entry || !data() )
        return false;

    entry->SetWidth( std::max( aWidth, 0 ) );
    syncMap( *profile );
    manage( aProfile ).EnsureRow( LSET::Name( aLayer ) ).WidthLocked = true;
    return needsSolve( aProfile );
}


bool IMPEDANCE_PANEL_MODEL::SetGap( const wxString& aProfile, PCB_LAYER_ID aLayer, int aGap )
{
    TUNING_PROFILE*                        profile = findProfile( aProfile );
    DELAY_PROFILE_TRACK_PROPAGATION_ENTRY* entry = profile ? findEntry( *profile, aLayer ) : nullptr;

    if( !entry || !data() )
        return false;

    entry->SetDiffPairGap( std::max( aGap, 0 ) );
    syncMap( *profile );
    manage( aProfile ).EnsureRow( LSET::Name( aLayer ) ).GapLocked = true;
    return needsSolve( aProfile );
}


bool IMPEDANCE_PANEL_MODEL::Unlock( const wxString& aProfile, PCB_LAYER_ID aLayer, bool aWidth )
{
    TUNING_PROFILE*                        profile = findProfile( aProfile );
    DELAY_PROFILE_TRACK_PROPAGATION_ENTRY* entry = profile ? findEntry( *profile, aLayer ) : nullptr;

    if( !entry || !data() )
        return false;

    // Back to auto: the value counts as the solver's, so the next solve replaces it
    IMPEDANCE_ROW_DATA& row = manage( aProfile ).EnsureRow( LSET::Name( aLayer ) );

    if( aWidth )
    {
        row.WidthLocked = false;
        row.LastWidth = entry->GetWidth();
    }
    else
    {
        row.GapLocked = false;
        row.LastGap = entry->GetDiffPairGap();
    }

    return needsSolve( aProfile );
}


bool IMPEDANCE_PANEL_MODEL::SetReferences( const wxString& aProfile, PCB_LAYER_ID aLayer, REFERENCE_LAYERS aRefs )
{
    TUNING_PROFILE*                        profile = findProfile( aProfile );
    DELAY_PROFILE_TRACK_PROPAGATION_ENTRY* entry = profile ? findEntry( *profile, aLayer ) : nullptr;

    if( !entry || !data() )
        return false;

    entry->SetTopReferenceLayer( aRefs.first );
    entry->SetBottomReferenceLayer( aRefs.second );
    syncMap( *profile );
    manage( aProfile );
    return needsSolve( aProfile );
}


bool IMPEDANCE_PANEL_MODEL::AddRow( const wxString& aProfile, PCB_LAYER_ID aLayer )
{
    TUNING_PROFILE* profile = findProfile( aProfile );

    if( !profile || !data() || findEntry( *profile, aLayer ) )
        return false;

    const BOARD_IMPEDANCE impedance( m_board );

    if( impedance.CopperIndex( aLayer ) < 0 )
        return false;

    profile->m_TrackPropagationEntries.push_back( defaultEntry( impedance, *profile, aLayer ) );
    syncMap( *profile );
    manage( aProfile );
    return needsSolve( aProfile );
}


bool IMPEDANCE_PANEL_MODEL::RemoveRow( const wxString& aProfile, PCB_LAYER_ID aLayer )
{
    TUNING_PROFILE* profile = findProfile( aProfile );

    if( !profile || !data() || !findEntry( *profile, aLayer ) )
        return false;

    std::erase_if( profile->m_TrackPropagationEntries,
                   [&]( const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& e ) { return e.GetSignalLayer() == aLayer; } );
    syncMap( *profile );

    IMPEDANCE_PROFILE_DATA& managed = manage( aProfile );
    std::erase_if( managed.Rows, [&]( const IMPEDANCE_ROW_DATA& r ) { return r.Layer == LSET::Name( aLayer ); } );
    return false;
}


std::vector<wxString> IMPEDANCE_PANEL_MODEL::SetFabAllowances( const IMPEDANCE_FAB_ALLOWANCES& aFab )
{
    std::vector<wxString>   toSolve;
    IMPEDANCE_PROJECT_DATA* d = data();

    if( !d )
        return toSolve;

    d->Fab = aFab;

    for( const IMPEDANCE_PROFILE_DATA& profile : d->Profiles )
    {
        if( profile.Auto && findProfile( profile.Name ) )
            toSolve.push_back( profile.Name );
    }

    return toSolve;
}


void IMPEDANCE_PANEL_MODEL::SetPendingChanges( std::vector<IMPEDANCE_CHANGE> aChanges )
{
    m_pending = std::move( aChanges );
}


void IMPEDANCE_PANEL_MODEL::AcknowledgeChanges()
{
    m_pending.clear();
}


wxString IMPEDANCE_PANEL_MODEL::BannerText() const
{
    if( m_pending.empty() )
        return wxEmptyString;

    const wxString arrow = wxString::FromUTF8( " \xE2\x86\x92 " );
    std::set<wxString> profileNames;

    for( const IMPEDANCE_CHANGE& change : m_pending )
        profileNames.insert( change.Profile );

    wxString text = _( "Stackup changed:" );
    bool     first = true;

    for( const IMPEDANCE_CHANGE& change : m_pending )
    {
        text += first ? wxS( " " ) : wxS( ", " );
        first = false;

        if( profileNames.size() > 1 )
            text += change.Profile + wxS( " " );

        text += layerName( change.Layer ) + wxS( " " ) + formatMm( change.OldWidth ) + arrow
                + formatMm( change.NewWidth ) + wxS( " mm" );

        if( change.OldGap != change.NewGap )
        {
            text += wxS( " (" ) + _( "gap" ) + wxS( " " ) + formatMm( change.OldGap ) + arrow
                    + formatMm( change.NewGap ) + wxS( " mm)" );
        }
    }

    return text;
}
