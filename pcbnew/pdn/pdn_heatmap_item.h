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


/**
 * @file pdn_heatmap_item.h
 * kicad-custom PDN IR drop: the result drawn over the board as a colour map.
 */

#ifndef PDN_HEATMAP_ITEM_H
#define PDN_HEATMAP_ITEM_H

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include <eda_item.h>
#include <layer_ids.h>

#include <pdn/pdn_field.h>

/// A run of pixels of one colour along a raster row: [m_X0, m_X1] on row m_Row
struct PDN_RUN
{
    int                    m_Row = 0;
    int                    m_X0 = 0;
    int                    m_X1 = 0;
    std::array<uint8_t, 3> m_Rgb = { 0, 0, 0 };
};


/// The raster's copper pixels as runs, each colour channel quantised to aLevels levels
std::vector<PDN_RUN> PdnRasterRuns( const PDN_RASTER& aRaster, int aLevels );

/// The index range [first, last) of the runs on rows aRow0..aRow1 (aRuns sorted by row)
std::pair<size_t, size_t> PdnRunsInRows( const std::vector<PDN_RUN>& aRuns, int aRow0, int aRow1 );




/**
 * A view-only item (like the ratsnest): one layer of a PDN_FIELD drawn over the board as a colour
 * map.  The field is rasterised, and each run of equal colour along a raster row is drawn as one
 * translucent rectangle on LAYER_GP_OVERLAY.  Not a bitmap: OpenGL draws bitmaps straight into
 * the main buffer, under the cached copper.  Not a cached layer: the canvas recolours a cached
 * item to one colour whenever layer colours change (the active layer, high contrast).  The runs
 * are built on first draw and kept until the field, quantity or layer changes.
 */
class PDN_HEATMAP_ITEM : public EDA_ITEM
{
public:
    static constexpr int MAX_PIXELS = 1024;
    static constexpr int COLOUR_LEVELS = 32;

    PDN_HEATMAP_ITEM();
    ~PDN_HEATMAP_ITEM() override;

    void SetField( std::shared_ptr<const PDN_FIELD> aField );
    void SetQuantity( PDN_QUANTITY aQuantity );
    void SetLayer( PCB_LAYER_ID aLayer );
    void SetOpacity( double aOpacity );

    std::shared_ptr<const PDN_FIELD> GetField() const { return m_field; }
    PDN_QUANTITY                     GetQuantity() const { return m_quantity; }
    PCB_LAYER_ID                     DrawnLayer() const { return m_layer; }
    double                           GetOpacity() const { return m_opacity; }

    /// The copper of the drawn layer (empty when the field has nothing there)
    const BOX2I ViewBBox() const override;

    void ViewDraw( int aLayer, KIGFX::VIEW* aView ) const override;

    std::vector<int> ViewGetLayers() const override;

    bool HitTest( const VECTOR2I& aPoint, int aAccuracy = 0 ) const override { return false; }

#if defined( DEBUG )
    void Show( int x, std::ostream& st ) const override {}
#endif

    wxString GetClass() const override { return wxT( "PDN_HEATMAP_ITEM" ); }

private:
    void invalidate();

    std::shared_ptr<const PDN_FIELD> m_field;
    PDN_QUANTITY                     m_quantity = PDN_QUANTITY::DROP;
    PCB_LAYER_ID                     m_layer = F_Cu;
    double                           m_opacity = 0.7;

    mutable std::mutex           m_cacheMutex;
    mutable bool                 m_cacheValid = false;
    mutable std::vector<PDN_RUN> m_runs;
    mutable VECTOR2D             m_originMm;
    mutable double               m_mmPerPx = 0.0;
};

#endif // PDN_HEATMAP_ITEM_H
