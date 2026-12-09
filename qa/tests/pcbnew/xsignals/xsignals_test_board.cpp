/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "xsignals_test_board.h"

#include <filesystem>
#include <fstream>

#include <boost/test/unit_test.hpp>

#include <board_design_settings.h>
#include <component_classes/component_class_manager.h>
#include <drc/drc_engine.h>
#include <footprint.h>
#include <length_delay_calculation/length_delay_calculation.h>
#include <netclass.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_field.h>
#include <pcb_marker.h>
#include <pcb_track.h>
#include <pcb_io/kicad_sexpr/pcb_io_kicad_sexpr.h>
#include <project.h>
#include <project/net_settings.h>
#include <project/project_file.h>
#include <project/tuning_profiles.h>
#include <zone.h>


XSIGNALS_BOARD::XSIGNALS_BOARD()
{
    m_settings.LoadProject( "" );
    m_board = std::make_unique<BOARD>();
    m_board->SetProject( &m_settings.Prj() );
    m_board->GetDesignSettings().SetCopperLayerCount( 2 );
}


XSIGNALS_BOARD::~XSIGNALS_BOARD()
{
    if( m_board )
        m_board->SetProject( nullptr );
}


NETINFO_ITEM* XSIGNALS_BOARD::Net( const wxString& aName )
{
    if( NETINFO_ITEM* net = m_board->FindNet( aName ) )
        return net;

    NETINFO_ITEM* net = new NETINFO_ITEM( m_board.get(), aName, (int) m_board->GetNetCount() );
    m_board->Add( net );
    return net;
}


FOOTPRINT* XSIGNALS_BOARD::Part( const wxString& aRef, const std::vector<PAD_SPEC>& aPads, PCB_LAYER_ID aLayer )
{
    FOOTPRINT* fp = new FOOTPRINT( m_board.get() );
    fp->SetReference( aRef );

    if( !aPads.empty() )
        fp->SetPosition( VECTOR2I( (int) XsMm( aPads.front().x ), (int) XsMm( aPads.front().y ) ) );

    int number = 1;

    for( const PAD_SPEC& spec : aPads )
    {
        PAD* pad = new PAD( fp );
        pad->SetAttribute( PAD_ATTRIB::SMD );
        pad->SetLayerSet( PAD::SMDMask() );
        pad->SetShape( PADSTACK::ALL_LAYERS, PAD_SHAPE::RECTANGLE );
        pad->SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( (int) XsMm( 0.5 ), (int) XsMm( 0.5 ) ) );
        pad->SetPosition( VECTOR2I( (int) XsMm( spec.x ), (int) XsMm( spec.y ) ) );
        pad->SetNumber( wxString::Format( wxS( "%d" ), number++ ) );

        if( !spec.net.IsEmpty() )
            pad->SetNet( Net( spec.net ) );

        pad->SetPinType( spec.pinType );
        fp->Add( pad );
    }

    m_board->Add( fp );

    if( aLayer == B_Cu )
        fp->Flip( fp->GetPosition(), FLIP_DIRECTION::TOP_BOTTOM );

    return fp;
}


FOOTPRINT* XSIGNALS_BOARD::Fp( const wxString& aRef )
{
    FOOTPRINT* fp = m_board->FindFootprintByReference( aRef );
    BOOST_REQUIRE_MESSAGE( fp, "footprint " << aRef << " exists" );
    return fp;
}


FOOTPRINT* XSIGNALS_BOARD::endFootprint( const wxString& aRef, double aX, double aY )
{
    if( FOOTPRINT* fp = m_board->FindFootprintByReference( aRef ) )
        return fp;

    // The GND pad is power_in, so an end part with one signal pad never bridges.
    FOOTPRINT* fp = Part( aRef, { { aX + ( aRef == wxS( "U1" ) ? -2.0 : 2.0 ), aY, wxS( "GND" ), wxS( "power_in" ) } } );
    fp->Pads().front()->SetNumber( wxS( "G" ) );
    return fp;
}


void XSIGNALS_BOARD::AddSeriesLine( const std::vector<wxString>& aNets, double aY, const std::vector<double>& aPartX,
                                    double aEndX, const wxString& aPartPrefix )
{
    BOOST_REQUIRE_EQUAL( aNets.size(), aPartX.size() + 1 );

    auto addEndPad = [&]( const wxString& aRef, double aX, const wxString& aNet )
    {
        FOOTPRINT* fp = endFootprint( aRef, aX, aY );
        int        number = 1;

        for( PAD* existing : fp->Pads() )
        {
            if( existing->GetNumber() != wxS( "G" ) )
                number++;
        }

        PAD* pad = new PAD( fp );
        pad->SetAttribute( PAD_ATTRIB::SMD );
        pad->SetLayerSet( PAD::SMDMask() );
        pad->SetShape( PADSTACK::ALL_LAYERS, PAD_SHAPE::RECTANGLE );
        pad->SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( (int) XsMm( 0.5 ), (int) XsMm( 0.5 ) ) );
        pad->SetPosition( VECTOR2I( (int) XsMm( aX ), (int) XsMm( aY ) ) );
        pad->SetNumber( wxString::Format( wxS( "%d" ), number ) );
        pad->SetNet( Net( aNet ) );
        pad->SetPinType( wxS( "bidirectional" ) );
        fp->Add( pad );
    };

    addEndPad( wxS( "U1" ), 0.0, aNets.front() );
    addEndPad( wxS( "U2" ), aEndX, aNets.back() );

    double x = 0.0;

    for( size_t k = 0; k < aPartX.size(); ++k )
    {
        Track( x, aY, aPartX[k], aY, aNets[k] );

        Part( wxString::Format( wxS( "%s%d" ), aPartPrefix, m_nextPart++ ),
              { { aPartX[k], aY, aNets[k] }, { aPartX[k] + 1.0, aY, aNets[k + 1] } } );

        x = aPartX[k] + 1.0;
    }

    Track( x, aY, aEndX, aY, aNets.back() );
}


PCB_TRACK* XSIGNALS_BOARD::Track( double aX1, double aY1, double aX2, double aY2, const wxString& aNet,
                                  PCB_LAYER_ID aLayer )
{
    PCB_TRACK* track = new PCB_TRACK( m_board.get() );
    track->SetStart( VECTOR2I( (int) XsMm( aX1 ), (int) XsMm( aY1 ) ) );
    track->SetEnd( VECTOR2I( (int) XsMm( aX2 ), (int) XsMm( aY2 ) ) );
    track->SetWidth( (int) XsMm( 0.2 ) );
    track->SetLayer( aLayer );
    track->SetNet( Net( aNet ) );
    m_board->Add( track );
    return track;
}


PCB_VIA* XSIGNALS_BOARD::Via( double aX, double aY, const wxString& aNet )
{
    PCB_VIA* via = new PCB_VIA( m_board.get() );
    via->SetViaType( VIATYPE::THROUGH );
    via->SetPosition( VECTOR2I( (int) XsMm( aX ), (int) XsMm( aY ) ) );
    via->SetLayerPair( F_Cu, B_Cu );
    via->SetWidth( PADSTACK::ALL_LAYERS, (int) XsMm( 0.6 ) );
    via->SetDrill( (int) XsMm( 0.3 ) );
    via->SetNet( Net( aNet ) );
    m_board->Add( via );
    return via;
}


ZONE* XSIGNALS_BOARD::Zone( const wxString& aNet, double aX1, double aY1, double aX2, double aY2 )
{
    ZONE* zone = new ZONE( m_board.get() );
    zone->SetLayer( F_Cu );
    zone->AppendCorner( VECTOR2I( (int) XsMm( aX1 ), (int) XsMm( aY1 ) ), -1 );
    zone->AppendCorner( VECTOR2I( (int) XsMm( aX2 ), (int) XsMm( aY1 ) ), -1 );
    zone->AppendCorner( VECTOR2I( (int) XsMm( aX2 ), (int) XsMm( aY2 ) ), -1 );
    zone->AppendCorner( VECTOR2I( (int) XsMm( aX1 ), (int) XsMm( aY2 ) ), -1 );
    zone->SetNet( Net( aNet ) );
    m_board->Add( zone );
    return zone;
}


void XSIGNALS_BOARD::SetField( FOOTPRINT* aFootprint, const wxString& aName, const wxString& aValue )
{
    PCB_FIELD* field = aFootprint->GetField( aName );

    if( !field )
    {
        field = new PCB_FIELD( aFootprint, FIELD_T::USER, aName );
        aFootprint->Add( field );
    }

    field->SetText( aValue );
}


void XSIGNALS_BOARD::SetComponentClass( FOOTPRINT* aFootprint, const wxString& aClass )
{
    COMPONENT_CLASS_MANAGER& mgr = m_board->GetComponentClassManager();
    aFootprint->SetStaticComponentClass( mgr.GetEffectiveStaticComponentClass( { aClass } ) );
}


XSIGNALS_SETTINGS& XSIGNALS_BOARD::Settings()
{
    return m_board->GetProject()->GetProjectFile().m_XSignals;
}


void XSIGNALS_BOARD::SetMode( XSIGNALS_MODE aMode )
{
    Settings().m_Mode = aMode;
    m_board->RebuildNetChains();
}


void XSIGNALS_BOARD::SetTimeDomainProfile( double aFCuPsPerMm, double aBCuPsPerMm )
{
    std::shared_ptr<TUNING_PROFILES> profiles =
            m_board->GetProject()->GetProjectFile().TuningProfileParameters();

    TUNING_PROFILE profile;
    profile.m_ProfileName = wxS( "TD" );
    profile.m_Type = TUNING_PROFILE::PROFILE_TYPE::SINGLE;
    profile.m_TargetImpedance = 50.0;
    profile.m_EnableTimeDomainTuning = true;
    profile.m_ViaPropagationDelay = 0;

    for( auto [layer, psPerMm] : { std::pair<PCB_LAYER_ID, double>{ F_Cu, aFCuPsPerMm },
                                   std::pair<PCB_LAYER_ID, double>{ B_Cu, aBCuPsPerMm } } )
    {
        DELAY_PROFILE_TRACK_PROPAGATION_ENTRY entry;
        entry.SetSignalLayer( layer );
        entry.SetWidth( (int) XsMm( 0.2 ) );
        entry.SetDelay( (int) XsPs( psPerMm ) );
        entry.SetEnableTimeDomainTuning( true );
        profile.m_TrackPropagationEntries.push_back( entry );
        profile.m_TrackPropagationEntriesMap[layer] = entry;
    }

    profiles->ClearTuningProfiles();
    profiles->AddTuningProfile( std::move( profile ) );

    m_board->GetDesignSettings().m_NetSettings->GetDefaultNetclass()->SetTuningProfile( wxS( "TD" ) );
    m_board->GetLengthCalculation()->SynchronizeTuningProfileProperties();
    m_board->SynchronizeNetsAndNetClasses( false );
}


void XSIGNALS_BOARD::ClearTimeDomainProfile()
{
    m_board->GetProject()->GetProjectFile().TuningProfileParameters()->ClearTuningProfiles();
    m_board->GetDesignSettings().m_NetSettings->GetDefaultNetclass()->SetTuningProfile( wxEmptyString );
    m_board->GetLengthCalculation()->SynchronizeTuningProfileProperties();
    m_board->SynchronizeNetsAndNetClasses( false );
}


std::vector<DRC_ITEM> XSIGNALS_BOARD::RunDrc( const std::string& aDru, int aErrorCode )
{
    namespace fs = std::filesystem;

    fs::path tmpDir = fs::temp_directory_path() / "kicad_xsignals_drc";
    fs::create_directories( tmpDir );
    fs::path druPath = tmpDir / "xsignals.kicad_dru";

    {
        std::ofstream out( druPath );
        out << aDru;
    }

    m_board->BuildConnectivity();

    BOARD_DESIGN_SETTINGS& bds = m_board->GetDesignSettings();
    auto                   drcEngine = std::make_shared<DRC_ENGINE>( m_board.get(), &bds );

    drcEngine->InitEngine( wxFileName( wxString( druPath.string() ) ) );
    bds.m_DRCEngine = drcEngine;
    bds.m_DRCSeverities[aErrorCode] = SEVERITY::RPT_SEVERITY_ERROR;

    std::vector<DRC_ITEM> violations;

    drcEngine->SetViolationHandler(
            [&]( const std::shared_ptr<DRC_ITEM>& aItem, const VECTOR2I&, int,
                 const std::function<void( PCB_MARKER* )>& )
            {
                if( aItem->GetErrorCode() == aErrorCode )
                    violations.push_back( *aItem );
            } );

    drcEngine->RunTests( EDA_UNITS::MM, true, false );

    std::error_code ec;
    fs::remove( druPath, ec );

    return violations;
}


const NET_CHAIN& XSIGNALS_BOARD::Chain( const wxString& aName )
{
    const NET_CHAIN* chain = m_board->GetNetChains().Find( aName );

    if( !chain )
    {
        wxString names;

        for( const NET_CHAIN& c : m_board->GetNetChains().All() )
            names << c.name << wxS( " " );

        BOOST_TEST_MESSAGE( "chains: " << names );
    }

    BOOST_REQUIRE_MESSAGE( chain, "chain " << aName << " exists" );
    return *chain;
}


void XSIGNALS_BOARD::Save( const wxString& aBasePath, const std::string& aDru )
{
    wxFileName base( aBasePath );

    PCB_IO_KICAD_SEXPR io;
    io.SaveBoard( aBasePath + wxS( ".kicad_pcb" ), m_board.get() );

    // The default project is nameless; write the settings into a real project file.
    {
        std::ofstream pro( ( aBasePath + wxS( ".kicad_pro" ) ).ToStdString() );
        nlohmann::json js = { { "meta", { { "filename", ( base.GetName() + wxS( ".kicad_pro" ) ).ToStdString() },
                                          { "version", 3 } } } };
        js["kicad_custom_xsignals"] = Settings().ToJson();
        pro << js.dump( 2 ) << std::endl;
    }

    if( !aDru.empty() )
    {
        std::ofstream dru( ( aBasePath + wxS( ".kicad_dru" ) ).ToStdString() );
        dru << aDru;
    }
}
