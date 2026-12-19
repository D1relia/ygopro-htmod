#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>
#include "game.h"
#include "CGUITTFont.h"
#include "client_card.h"
#include "materials.h"
#include "image_manager.h"
#include "data_manager.h"
#include "deck_manager.h"
#include "sound_manager.h"
#include "duelclient.h"

namespace ygo {

namespace {
void ZoneDrawRoundedFill(irr::video::IVideoDriver* driver, const irr::core::recti& r, irr::s32 rad,
	irr::video::SColor col, const irr::core::recti* clip = nullptr, bool roundTop = true, bool roundBottom = true);
void ZoneDrawRoundedBorder(irr::video::IVideoDriver* driver, const irr::core::recti& r, irr::s32 rad,
	irr::video::SColor col, const irr::core::recti* clip = nullptr);
}

static void DrawGlassPill(irr::video::IVideoDriver* driver, const irr::core::recti& rc, irr::s32 rad,
	irr::video::SColor topCol, irr::video::SColor botCol, irr::video::SColor bdCol, bool drawBorder) {
	irr::s32 w = rc.getWidth();
	irr::s32 h = rc.getHeight();
	if(w <= 0 || h <= 0)
		return;
	rad = std::min(rad, std::min(w / 2, h / 2));
	auto rowInset = [&](irr::s32 row) -> irr::s32 {
		if(rad <= 0)
			return 0;
		irr::f32 dy = 0.0f;
		if(row < rad)
			dy = static_cast<irr::f32>(rad - row) - 0.5f;
		else if(row >= h - rad)
			dy = static_cast<irr::f32>(row - (h - rad) + 1) - 0.5f;
		if(dy <= 0.0f)
			return 0;
		irr::f32 r = static_cast<irr::f32>(rad);
		irr::f32 dx = irr::core::squareroot(std::max(0.0f, r * r - dy * dy));
		return static_cast<irr::s32>(r - dx + 0.5f);
	};
	for(irr::s32 y = 0; y < h; ++y) {
		irr::s32 inset = rowInset(y);
		irr::s32 x1 = rc.UpperLeftCorner.X + inset;
		irr::s32 x2 = rc.LowerRightCorner.X - inset;
		if(x2 <= x1)
			continue;
		irr::s32 py = rc.UpperLeftCorner.Y + y;
		irr::f32 t = (h > 1) ? static_cast<irr::f32>(y) / static_cast<irr::f32>(h - 1) : 0.0f;
		irr::video::SColor rowCol(
			static_cast<irr::u32>(static_cast<irr::s32>(topCol.getAlpha()) + (static_cast<irr::s32>(botCol.getAlpha()) - static_cast<irr::s32>(topCol.getAlpha())) * t),
			static_cast<irr::u32>(static_cast<irr::s32>(topCol.getRed()) + (static_cast<irr::s32>(botCol.getRed()) - static_cast<irr::s32>(topCol.getRed())) * t),
			static_cast<irr::u32>(static_cast<irr::s32>(topCol.getGreen()) + (static_cast<irr::s32>(botCol.getGreen()) - static_cast<irr::s32>(topCol.getGreen())) * t),
			static_cast<irr::u32>(static_cast<irr::s32>(topCol.getBlue()) + (static_cast<irr::s32>(botCol.getBlue()) - static_cast<irr::s32>(topCol.getBlue())) * t));
		driver->draw2DRectangle(rowCol, irr::core::recti(x1, py, x2, py + 1));
		if(drawBorder && bdCol.getAlpha() > 0) {
			if(y == 0 || y == h - 1) {
				driver->draw2DRectangle(bdCol, irr::core::recti(x1, py, x2, py + 1));
			} else {
				irr::s32 refY = (y < rad) ? (y - 1) : (y >= h - rad ? (y + 1) : y);
				irr::s32 edgeW = std::max<irr::s32>(1, rowInset(refY) - inset);
				driver->draw2DRectangle(bdCol, irr::core::recti(x1, py, std::min(x2, x1 + edgeW), py + 1));
				driver->draw2DRectangle(bdCol, irr::core::recti(std::max(x1, x2 - edgeW), py, x2, py + 1));
			}
		}
	}
}

void Game::Draw2DImageQuad(irr::video::IVideoDriver* driver, irr::video::ITexture* texture,
						   const irr::core::recti& sourceRect, const irr::core::vector2di corners[4],
						   bool useAlphaChannel, irr::video::SColor color) {
	if (!texture)
		return;

	irr::video::SMaterial material;
	irr::core::matrix4 oldProjMat = driver->getTransform(irr::video::ETS_PROJECTION);
	driver->setTransform(irr::video::ETS_PROJECTION, irr::core::matrix4());
	irr::core::matrix4 oldViewMat = driver->getTransform(irr::video::ETS_VIEW);
	driver->setTransform(irr::video::ETS_VIEW, irr::core::matrix4());
	irr::core::matrix4 oldWorldMat = driver->getTransform(irr::video::ETS_WORLD);
	driver->setTransform(irr::video::ETS_WORLD, irr::core::matrix4());

	irr::core::vector2df uvCorner[4];
	uvCorner[0] = irr::core::vector2df((irr::f32)sourceRect.UpperLeftCorner.X, (irr::f32)sourceRect.UpperLeftCorner.Y);
	uvCorner[1] = irr::core::vector2df((irr::f32)sourceRect.LowerRightCorner.X, (irr::f32)sourceRect.UpperLeftCorner.Y);
	uvCorner[2] = irr::core::vector2df((irr::f32)sourceRect.UpperLeftCorner.X, (irr::f32)sourceRect.LowerRightCorner.Y);
	uvCorner[3] = irr::core::vector2df((irr::f32)sourceRect.LowerRightCorner.X, (irr::f32)sourceRect.LowerRightCorner.Y);
	const irr::f32 invW = 1.0f / (irr::f32)texture->getOriginalSize().Width;
	const irr::f32 invH = 1.0f / (irr::f32)texture->getOriginalSize().Height;
	for (int x = 0; x < 4; x++)
		uvCorner[x] = irr::core::vector2df(uvCorner[x].X * invW, uvCorner[x].Y * invH);

	irr::video::S3DVertex vertices[4];
	static const irr::u16 indices[6] = { 0, 1, 2, 3, 2, 1 };
	const irr::f32 screenWidth = (irr::f32)driver->getScreenSize().Width;
	const irr::f32 screenHeight = (irr::f32)driver->getScreenSize().Height;
	for (int x = 0; x < 4; x++)
	{
		vertices[x].Pos = irr::core::vector3df(
			((corners[x].X / screenWidth) - 0.5f) * 2.0f,
			((corners[x].Y / screenHeight) - 0.5f) * -2.0f, 1.0f);
		vertices[x].TCoords = uvCorner[x];
		vertices[x].Color = color;
	}

	material.Lighting = false;
	material.ZWriteEnable = irr::video::EZW_OFF;
	material.TextureLayer[0].Texture = texture;
	material.TextureLayer[0].BilinearFilter = true;
	material.TextureLayer[0].TrilinearFilter = true;
	material.TextureLayer[0].TextureWrapU = irr::video::ETC_CLAMP_TO_EDGE;
	material.TextureLayer[0].TextureWrapV = irr::video::ETC_CLAMP_TO_EDGE;
	material.MaterialType = useAlphaChannel ?
		irr::video::EMT_TRANSPARENT_ALPHA_CHANNEL : irr::video::EMT_SOLID;
	driver->setMaterial(material);
	driver->drawIndexedTriangleList(&vertices[0], 4, &indices[0], 2);

	driver->setTransform(irr::video::ETS_PROJECTION, oldProjMat);
	driver->setTransform(irr::video::ETS_VIEW, oldViewMat);
	driver->setTransform(irr::video::ETS_WORLD, oldWorldMat);
}

void Game::Draw2DImageFiltered(irr::video::IVideoDriver* driver, irr::video::ITexture* texture,
							   const irr::core::recti& destRect, const irr::core::recti* clipRect,
							   bool useAlphaChannel, irr::video::SColor color) {
	if(!driver || !texture)
		return;
	const irr::s32 dstW = destRect.getWidth();
	const irr::s32 dstH = destRect.getHeight();
	if(dstW <= 0 || dstH <= 0)
		return;

	irr::core::recti clipped = destRect;
	if(clipRect)
		clipped.clipAgainst(*clipRect);
	if(!clipped.isValid() || clipped.getWidth() <= 0 || clipped.getHeight() <= 0)
		return;

	const auto screenSz = driver->getCurrentRenderTargetSize();
	if(screenSz.Width == 0 || screenSz.Height == 0)
		return;

	const irr::f32 invDstW = 1.0f / static_cast<irr::f32>(dstW);
	const irr::f32 invDstH = 1.0f / static_cast<irr::f32>(dstH);
	const irr::f32 u0 = static_cast<irr::f32>(clipped.UpperLeftCorner.X - destRect.UpperLeftCorner.X) * invDstW;
	const irr::f32 v0 = static_cast<irr::f32>(clipped.UpperLeftCorner.Y - destRect.UpperLeftCorner.Y) * invDstH;
	const irr::f32 u1 = static_cast<irr::f32>(clipped.LowerRightCorner.X - destRect.UpperLeftCorner.X) * invDstW;
	const irr::f32 v1 = static_cast<irr::f32>(clipped.LowerRightCorner.Y - destRect.UpperLeftCorner.Y) * invDstH;

	const irr::f32 sw = static_cast<irr::f32>(screenSz.Width);
	const irr::f32 sh = static_cast<irr::f32>(screenSz.Height);
	const irr::f32 x0 = (static_cast<irr::f32>(clipped.UpperLeftCorner.X) / sw - 0.5f) * 2.0f;
	const irr::f32 x1 = (static_cast<irr::f32>(clipped.LowerRightCorner.X) / sw - 0.5f) * 2.0f;
	const irr::f32 y0 = (static_cast<irr::f32>(clipped.UpperLeftCorner.Y) / sh - 0.5f) * -2.0f;
	const irr::f32 y1 = (static_cast<irr::f32>(clipped.LowerRightCorner.Y) / sh - 0.5f) * -2.0f;

	irr::video::S3DVertex vertices[4];
	static const irr::u16 indices[6] = { 0, 1, 2, 3, 2, 1 };
	vertices[0] = irr::video::S3DVertex(x0, y0, 0.0f, 0, 0, 1, color, u0, v0);
	vertices[1] = irr::video::S3DVertex(x1, y0, 0.0f, 0, 0, 1, color, u1, v0);
	vertices[2] = irr::video::S3DVertex(x0, y1, 0.0f, 0, 0, 1, color, u0, v1);
	vertices[3] = irr::video::S3DVertex(x1, y1, 0.0f, 0, 0, 1, color, u1, v1);

	const irr::core::matrix4 oldProjMat = driver->getTransform(irr::video::ETS_PROJECTION);
	const irr::core::matrix4 oldViewMat = driver->getTransform(irr::video::ETS_VIEW);
	const irr::core::matrix4 oldWorldMat = driver->getTransform(irr::video::ETS_WORLD);
	driver->setTransform(irr::video::ETS_PROJECTION, irr::core::matrix4());
	driver->setTransform(irr::video::ETS_VIEW, irr::core::matrix4());
	driver->setTransform(irr::video::ETS_WORLD, irr::core::matrix4());

	irr::video::SMaterial material;
	material.Lighting = false;
	material.ZBuffer = irr::video::ECFN_DISABLED;
	material.ZWriteEnable = irr::video::EZW_OFF;
	material.BackfaceCulling = false;
	material.TextureLayer[0].Texture = texture;
	material.TextureLayer[0].BilinearFilter = true;
	material.TextureLayer[0].TrilinearFilter = true;
	material.TextureLayer[0].AnisotropicFilter = 8;
	material.TextureLayer[0].TextureWrapU = irr::video::ETC_CLAMP_TO_EDGE;
	material.TextureLayer[0].TextureWrapV = irr::video::ETC_CLAMP_TO_EDGE;
	material.MaterialType = useAlphaChannel ?
		irr::video::EMT_TRANSPARENT_ALPHA_CHANNEL : irr::video::EMT_SOLID;
	driver->setMaterial(material);
	driver->drawIndexedTriangleList(vertices, 4, indices, 2);

	driver->setTransform(irr::video::ETS_PROJECTION, oldProjMat);
	driver->setTransform(irr::video::ETS_VIEW, oldViewMat);
	driver->setTransform(irr::video::ETS_WORLD, oldWorldMat);
}

void Game::DrawSelectionLine(irr::video::S3DVertex* vec, bool stipple, irr::video::SColor color) {
	static const int edgeStart[] = { 0, 1, 3, 2 };
	static const int edgeEnd[]   = { 1, 3, 2, 0 };
	const irr::core::matrix4 oldWorld = driver->getTransform(irr::video::ETS_WORLD);
	irr::core::vector3df wp[4];
	for(int i = 0; i < 4; ++i)
		oldWorld.transformVect(wp[i], vec[i].Pos);
	const irr::core::matrix4& view = driver->getTransform(irr::video::ETS_VIEW);
	irr::core::matrix4 pv = driver->getTransform(irr::video::ETS_PROJECTION);
	pv *= view;
	const auto sz = driver->getCurrentRenderTargetSize();
	if(sz.Width == 0 || sz.Height == 0)
		return;
	if(gameConf.modern_ui) {
		const irr::u32 rgb = color.color & 0x00ffffffu;
		if(rgb == 0x000000ffu)
			color = stipple ? irr::video::SColor(255, 56, 189, 248) : irr::video::SColor(255, 224, 242, 254);
		else if(rgb == 0x00ffff00u)
			color = stipple ? irr::video::SColor(255, 251, 191, 36) : irr::video::SColor(255, 56, 189, 248);
		else if(rgb == 0x0000ffffu)
			color = irr::video::SColor(255, 224, 242, 254);
		else if(rgb == 0x00ff0000u)
			color = irr::video::SColor(255, 251, 90, 104);
		else if(rgb == 0x0000ff00u)
			color = irr::video::SColor(255, 52, 211, 153);
	}
	const irr::f32 hw = sz.Width * 0.5f, hh = sz.Height * 0.5f;
	const irr::f32 xScale = sz.Width / static_cast<irr::f32>(GAME_WINDOW_WIDTH);
	const irr::f32 yScale = sz.Height / static_cast<irr::f32>(GAME_WINDOW_HEIGHT);
	const irr::f32 pixelScale = (xScale < yScale) ? xScale : yScale;
	constexpr irr::f32 kSelectionLineHalfThicknessScale = 0.2f; // screen-pixel scaling factor for selection outline thickness
	const irr::f32 thickMul = (gameConf.modern_ui && !stipple) ? 1.35f : 1.0f;
	const irr::f32 halfThick = matManager.mOutLine.Thickness * pixelScale * kSelectionLineHalfThicknessScale * thickMul;
	if(halfThick <= 0.0f)
		return;
	irr::core::matrix4 invPv;
	if(!pv.getInverse(invPv))
		return;
	struct ProjectedPoint {
		irr::core::vector2df screen;
		irr::f32 ndcZ;
	};
	const auto projectPoint = [&](const irr::core::vector3df& point, ProjectedPoint& projected) {
		irr::f32 clip[4] = { point.X, point.Y, point.Z, 1.0f };
		pv.multiplyWith1x4Matrix(clip);
		if(clip[3] <= 1e-6f)
			return false;
		const irr::f32 invW = 1.0f / clip[3];
		projected.screen = irr::core::vector2df(clip[0] * invW * hw, clip[1] * invW * hh);
		projected.ndcZ = clip[2] * invW;
		return true;
	};
	const auto unprojectScreen = [&](const irr::core::vector2df& screen, irr::f32 ndcZ) {
		irr::f32 point[4] = { screen.X / hw, screen.Y / hh, ndcZ, 1.0f };
		invPv.multiplyWith1x4Matrix(point);
		if(std::fabs(point[3]) < 1e-6f)
			return irr::core::vector3df();
		const irr::f32 invW = 1.0f / point[3];
		return irr::core::vector3df(point[0] * invW, point[1] * invW, point[2] * invW);
	};
	// must be static due to a VS2019 compiler bug
	static constexpr size_t THICK_LINE_VERTICES_PER_SEGMENT = 8;
	static constexpr size_t THICK_LINE_INDICES_PER_SEGMENT = 30;
	const auto lerpProjected = [](const ProjectedPoint& start, const ProjectedPoint& end, irr::f32 t) {
		ProjectedPoint result;
		result.screen = start.screen + (end.screen - start.screen) * t;
		result.ndcZ = start.ndcZ + (end.ndcZ - start.ndcZ) * t;
		return result;
	};
	const auto buildThickLine = [&](const ProjectedPoint& ps, const ProjectedPoint& pe,
	                                irr::video::S3DVertex* outVertices, irr::u16* outIndices, irr::u16 base) {
		const auto screenDirection = pe.screen - ps.screen;
		const irr::f32 screenLenSq = screenDirection.getLengthSQ();
		if(screenLenSq < 1e-4f) return false;
		const irr::f32 invScreenLen = 1.0f / std::sqrt(screenLenSq);
		const irr::core::vector2df dir = screenDirection * invScreenLen;
		const irr::core::vector2df perp(-dir.Y, dir.X);
		const irr::f32 feather = halfThick * 2.0f;
		const auto innerPerp = perp * halfThick;
		const auto outerPerp = perp * (halfThick + feather);
		const auto endFeather = dir * feather;
		static const irr::u16 idx[30] = {
			0, 1, 3, 0, 3, 2,
			4, 5, 0, 0, 5, 1,
			5, 6, 1, 1, 6, 3,
			6, 7, 3, 3, 7, 2,
			7, 4, 2, 2, 4, 0
		};
		const irr::core::vector3df normal(0.0f, 0.0f, -1.0f);
		irr::video::SColor transparent = color;
		transparent.setAlpha(0);
		outVertices[0] = irr::video::S3DVertex(unprojectScreen(ps.screen + innerPerp, ps.ndcZ), normal, color, irr::core::vector2df());
		outVertices[1] = irr::video::S3DVertex(unprojectScreen(pe.screen + innerPerp, pe.ndcZ), normal, color, irr::core::vector2df());
		outVertices[2] = irr::video::S3DVertex(unprojectScreen(ps.screen - innerPerp, ps.ndcZ), normal, color, irr::core::vector2df());
		outVertices[3] = irr::video::S3DVertex(unprojectScreen(pe.screen - innerPerp, pe.ndcZ), normal, color, irr::core::vector2df());
		outVertices[4] = irr::video::S3DVertex(unprojectScreen(ps.screen - endFeather + outerPerp, ps.ndcZ), normal, transparent, irr::core::vector2df());
		outVertices[5] = irr::video::S3DVertex(unprojectScreen(pe.screen + endFeather + outerPerp, pe.ndcZ), normal, transparent, irr::core::vector2df());
		outVertices[6] = irr::video::S3DVertex(unprojectScreen(pe.screen + endFeather - outerPerp, pe.ndcZ), normal, transparent, irr::core::vector2df());
		outVertices[7] = irr::video::S3DVertex(unprojectScreen(ps.screen - endFeather - outerPerp, ps.ndcZ), normal, transparent, irr::core::vector2df());
		for(size_t i = 0; i < THICK_LINE_INDICES_PER_SEGMENT; ++i)
			outIndices[i] = base + idx[i];
		return true;
	};
	if(gameConf.modern_ui) {
		irr::video::SMaterial outlineMat = matManager.mOutLine;
		outlineMat.ZWriteEnable = irr::video::EZW_OFF;
		driver->setMaterial(outlineMat);
	} else {
		driver->setMaterial(matManager.mOutLine);
	}
	driver->setTransform(irr::video::ETS_WORLD, irr::core::matrix4());
	const auto drawFixedSegments = [&](const auto& getSegment) {
		irr::video::S3DVertex vertices[4 * THICK_LINE_VERTICES_PER_SEGMENT];
		irr::u16 indices[4 * THICK_LINE_INDICES_PER_SEGMENT];
		size_t vertexCount = 0;
		size_t indexCount = 0;
		for(int i = 0; i < 4; ++i) {
			ProjectedPoint ps, pe;
			if(!getSegment(i, ps, pe))
				continue;
			if(buildThickLine(ps, pe, vertices + vertexCount, indices + indexCount, static_cast<irr::u16>(vertexCount))) {
				vertexCount += THICK_LINE_VERTICES_PER_SEGMENT;
				indexCount += THICK_LINE_INDICES_PER_SEGMENT;
			}
		}
		if(indexCount)
			driver->drawVertexPrimitiveList(vertices, static_cast<irr::u32>(vertexCount),
			    indices, static_cast<irr::u32>(indexCount / 3),
			    irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLES);
	};
	if(!stipple || gameConf.modern_ui) {
		drawFixedSegments([&](int i, ProjectedPoint& ps, ProjectedPoint& pe) {
			return projectPoint(wp[edgeStart[i]], ps) && projectPoint(wp[edgeEnd[i]], pe);
		});
	} else if(gameConf.solid_selection_line) {
		const bool firstHalf = linePattern < 15;
		const irr::f32 progress = firstHalf ? (linePattern + 1) / 15.0f : (linePattern - 14) / 15.0f;
		drawFixedSegments([&](int i, ProjectedPoint& ps, ProjectedPoint& pe) {
			const auto& s = wp[edgeStart[i]];
			const auto d = wp[edgeEnd[i]] - s;
			const bool forwardHalf = firstHalf == ((i & 1) == 0);
			const irr::f32 t0 = forwardHalf ? 0.0f : progress;
			const irr::f32 t1 = forwardHalf ? progress : 1.0f;
			return projectPoint(s + d * t0, ps) && projectPoint(s + d * t1, pe);
		});
	} else {
		constexpr size_t MAX_THICK_LINE_BATCH_VERTICES = size_t{1} << (sizeof(irr::u16) * 8);
		struct ProjectedEdge {
			ProjectedPoint start;
			ProjectedPoint end;
			irr::f32 screenLen;
			bool projected;
		};
		ProjectedEdge projectedEdges[4];
		for(int i = 0; i < 4; ++i) {
			auto& edge = projectedEdges[i];
			edge.projected = projectPoint(wp[edgeStart[i]], edge.start) && projectPoint(wp[edgeEnd[i]], edge.end);
			edge.screenLen = 1.0f;
			if(edge.projected)
				edge.screenLen = std::sqrt((edge.start.screen - edge.end.screen).getLengthSQ());
		}
		constexpr size_t RESERVED_THICK_LINE_SEGMENTS = 128;
		static std::vector<irr::video::S3DVertex> vertices;
		static std::vector<irr::u16> indices;
		vertices.clear();
		indices.clear();
		vertices.reserve(RESERVED_THICK_LINE_SEGMENTS * THICK_LINE_VERTICES_PER_SEGMENT);
		indices.reserve(RESERVED_THICK_LINE_SEGMENTS * THICK_LINE_INDICES_PER_SEGMENT);
		const auto drawBatch = [&]() {
			if(indices.empty())
				return;
			driver->drawVertexPrimitiveList(vertices.data(), static_cast<irr::u32>(vertices.size()),
			    indices.data(), static_cast<irr::u32>(indices.size() / 3),
			    irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLES);
			vertices.clear();
			indices.clear();
		};
		const auto appendProjectedThickLine = [&](const ProjectedPoint& ps, const ProjectedPoint& pe) {
			if(vertices.size() + THICK_LINE_VERTICES_PER_SEGMENT > MAX_THICK_LINE_BATCH_VERTICES)
				drawBatch();
			const auto base = static_cast<irr::u16>(vertices.size());
			const size_t oldVertexCount = vertices.size();
			const size_t oldIndexCount = indices.size();
			vertices.resize(oldVertexCount + THICK_LINE_VERTICES_PER_SEGMENT);
			indices.resize(oldIndexCount + THICK_LINE_INDICES_PER_SEGMENT);
			if(!buildThickLine(ps, pe, vertices.data() + oldVertexCount, indices.data() + oldIndexCount, base)) {
				vertices.resize(oldVertexCount);
				indices.resize(oldIndexCount);
			}
		};
		irr::f32 patternCursor = 0.0f;
		for(int i = 0; i < 4; ++i) {
			const auto& edge = projectedEdges[i];
			const irr::f32 screenLen = edge.screenLen;
			for(irr::f32 cursor = 0.0f; cursor < screenLen; ) {
				const int bit = static_cast<int>(patternCursor + cursor) & 0xf;
				if(!((stippleMask >> bit) & 1)) {
					irr::f32 runEnd = cursor + 1.0f;
					while(runEnd < screenLen && !((stippleMask >> (static_cast<int>(patternCursor + runEnd) & 0xf)) & 1))
						runEnd += 1.0f;
					cursor = runEnd;
					continue;
				}
				irr::f32 runEnd = cursor + 1.0f;
				while(runEnd < screenLen && ((stippleMask >> (static_cast<int>(patternCursor + runEnd) & 0xf)) & 1))
					runEnd += 1.0f;
				if(runEnd > screenLen)
					runEnd = screenLen;
				if(edge.projected) {
					appendProjectedThickLine(lerpProjected(edge.start, edge.end, cursor / screenLen),
					    lerpProjected(edge.start, edge.end, runEnd / screenLen));
				}
				cursor = runEnd;
			}
			patternCursor = std::fmod(patternCursor + screenLen, 16.0f);
		}
		drawBatch();
	}
	driver->setTransform(irr::video::ETS_WORLD, oldWorld);
}
void Game::DrawSelectionLine(irr::gui::IGUIElement* element, int width, irr::video::SColor color) {
	irr::core::recti pos = element->getAbsolutePosition();
	irr::s32 x1 = pos.UpperLeftCorner.X;
	irr::s32 x2 = pos.LowerRightCorner.X;
	irr::s32 y1 = pos.UpperLeftCorner.Y;
	irr::s32 y2 = pos.LowerRightCorner.Y;
	if(gameConf.modern_ui) {
		const irr::u32 rgb = color.color & 0x00ffffffu;
		if(rgb == 0x00ffff00u)
			color = irr::video::SColor(255, 251, 191, 36);
		else if(rgb == 0x000000ffu || rgb == 0x0000ffffu)
			color = irr::video::SColor(255, 56, 189, 248);
		else if(rgb == 0x00ff0000u)
			color = irr::video::SColor(255, 251, 90, 104);
		irr::s32 bw = std::max<irr::s32>(2, width);
		driver->draw2DRectangle(color, irr::core::recti(x1 - bw, y1 - bw, x2 + bw, y1));
		driver->draw2DRectangle(color, irr::core::recti(x1 - bw, y2, x2 + bw, y2 + bw));
		driver->draw2DRectangle(color, irr::core::recti(x1 - bw, y1, x1, y2));
		driver->draw2DRectangle(color, irr::core::recti(x2, y1, x2 + bw, y2));
		return;
	}
	irr::s32 w = pos.getWidth();
	irr::s32 h = pos.getHeight();
	if(linePattern < 15) {
		float progress = (linePattern + 1) / 15.0f;
		irr::s32 wp = w * progress;
		irr::s32 hp = h * progress;
		driver->draw2DRectangle(color, irr::core::recti(x1 - 1 - width, y1 - 1 - width, x1 + wp + 1 + width, y1 - 1));
		driver->draw2DRectangle(color, irr::core::recti(x2 - wp - 1 - width, y2 + 1, x2 + 1 + width, y2 + 1 + width));
		driver->draw2DRectangle(color, irr::core::recti(x1 - 1 - width, y1 - 1 - width, x1 - 1, y2 - hp + 1 + width));
		driver->draw2DRectangle(color, irr::core::recti(x2 + 1, y1 + hp - 1 - width, x2 + 1 + width, y2 + 1 + width));
	} else {
		float progress = (linePattern - 14) / 15.0f;
		irr::s32 wp = w * progress;
		irr::s32 hp = h * progress;
		driver->draw2DRectangle(color, irr::core::recti(x1 - 1 - width + wp, y1 - 1 - width, x2 + 1 + width, y1 - 1));
		driver->draw2DRectangle(color, irr::core::recti(x1 - 1 - width, y2 + 1, x2 - wp + 1 + width, y2 + 1 + width));
		driver->draw2DRectangle(color, irr::core::recti(x1 - 1 - width, y2 - hp - 1 - width, x1 - 1, y2 + 1 + width));
		driver->draw2DRectangle(color, irr::core::recti(x2 + 1, y1 - 1 - width, x2 + 1 + width, y1 + hp + 1 + width));
	}
}
void Game::DrawBackGround() {
	static int selFieldAlpha = 255;
	static int selFieldDAlpha = -10;
	//draw field spell card
	driver->setTransform(irr::video::ETS_WORLD, irr::core::IdentityMatrix);
	bool drawField = false;
	int rule = (dInfo.duel_rule >= 4) ? 1 : 0;
	int fieldAlphaPct = std::max(0, std::min(100, gameConf.field_spell_alpha));
	if(gameConf.draw_field_spell && fieldAlphaPct > 0) {
		int fieldcode1 = -1;
		int fieldcode2 = -1;
		if(dField.szone[0][5] && dField.szone[0][5]->position & POS_FACEUP)
			fieldcode1 = dField.szone[0][5]->code;
		if(dField.szone[1][5] && dField.szone[1][5]->position & POS_FACEUP)
			fieldcode2 = dField.szone[1][5]->code;
		int fieldcode = (fieldcode1 > 0) ? fieldcode1 : fieldcode2;
		irr::u32 alpha = static_cast<irr::u32>(fieldAlphaPct * 255 / 100);
		auto drawFieldMesh = [&](irr::video::ITexture* tex, const irr::video::S3DVertex* srcVerts) {
			if(!tex)
				return;
			if(!drawField) {
				// 先铺深色原版棋盘底板，再按不透明度叠场地贴图，避免画面发花
				irr::video::SMaterial baseMat = matManager.mTexture;
				baseMat.setTexture(0, imageManager.tField[rule]);
				baseMat.ZWriteEnable = irr::video::EZW_OFF;
				driver->setMaterial(baseMat);
				driver->drawVertexPrimitiveList(matManager.vField, 4, matManager.iRectangle, 2);
				drawField = true;
			}
			irr::video::S3DVertex verts[4];
			for(int k = 0; k < 4; ++k) {
				verts[k] = srcVerts[k];
				verts[k].Color = irr::video::SColor(alpha, 255, 255, 255);
			}
			irr::video::SMaterial fieldMat = matManager.mTexture;
			fieldMat.setTexture(0, tex);
			fieldMat.Lighting = false;
			fieldMat.ZWriteEnable = irr::video::EZW_OFF;
			if(alpha < 255)
				fieldMat.MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;
			driver->setMaterial(fieldMat);
			driver->drawVertexPrimitiveList(verts, 4, matManager.iRectangle, 2);
		};
		if(fieldcode1 > 0 && fieldcode2 > 0 && fieldcode1 != fieldcode2) {
			drawFieldMesh(imageManager.GetTextureField(fieldcode1), matManager.vFieldSpell1);
			drawFieldMesh(imageManager.GetTextureField(fieldcode2), matManager.vFieldSpell2);
		} else if(fieldcode > 0) {
			drawFieldMesh(imageManager.GetTextureField(fieldcode), matManager.vFieldSpell);
		}
	}
	matManager.mTexture.setTexture(0, drawField ? imageManager.tFieldTransparent[rule] : imageManager.tField[rule]);
	driver->setMaterial(matManager.mTexture);
	driver->drawVertexPrimitiveList(matManager.vField, 4, matManager.iRectangle, 2);
	//select field
	driver->setMaterial(matManager.mOutLine);
	if(dInfo.curMsg == MSG_SELECT_PLACE || dInfo.curMsg == MSG_SELECT_DISFIELD || dInfo.curMsg == MSG_HINT) {
		const bool isDisfield = (dInfo.curMsg == MSG_SELECT_DISFIELD);
		const irr::video::SColor lineBase = (gameConf.modern_ui && isDisfield)
			? irr::video::SColor(255, 251, 90, 104)
			: irr::video::SColor(0xff0000ff);
		auto drawZoneSelect = [&](irr::video::S3DVertex* zoneVerts, bool isSelected) {
			if(gameConf.modern_ui) {
				irr::video::S3DVertex fillVerts[4];
				const irr::u32 fillAlpha = isSelected ? 92u : 44u;
				const irr::video::SColor fillCol = isDisfield
					? irr::video::SColor(fillAlpha, 251, 90, 104)
					: (isSelected ? irr::video::SColor(fillAlpha, 186, 230, 253) : irr::video::SColor(fillAlpha, 56, 189, 248));
				for(int k = 0; k < 4; ++k) {
					fillVerts[k] = zoneVerts[k];
					fillVerts[k].Pos.Z += 0.005f;
					fillVerts[k].Color = fillCol;
				}
				irr::video::SMaterial fillMat;
				fillMat.Lighting = false;
				fillMat.ZWriteEnable = irr::video::EZW_OFF;
				fillMat.MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;
				driver->setMaterial(fillMat);
				driver->drawVertexPrimitiveList(fillVerts, 4, matManager.iRectangle, 2);
				driver->setMaterial(matManager.mOutLine);
			}
			DrawSelectionLine(zoneVerts, !isSelected, lineBase);
		};
		unsigned int filter = 0x1;
		for (int i = 0; i < 7; ++i, filter <<= 1) {
			if (dField.selectable_field & filter)
				drawZoneSelect(matManager.vFieldMzone[0][i], (dField.selected_field & filter) != 0);
		}
		filter = 0x100;
		for (int i = 0; i < 8; ++i, filter <<= 1) {
			if (dField.selectable_field & filter)
				drawZoneSelect(matManager.vFieldSzone[0][i][rule], (dField.selected_field & filter) != 0);
		}
		filter = 0x10000;
		for (int i = 0; i < 7; ++i, filter <<= 1) {
			if (dField.selectable_field & filter)
				drawZoneSelect(matManager.vFieldMzone[1][i], (dField.selected_field & filter) != 0);
		}
		filter = 0x1000000;
		for (int i = 0; i < 8; ++i, filter <<= 1) {
			if (dField.selectable_field & filter)
				drawZoneSelect(matManager.vFieldSzone[1][i][rule], (dField.selected_field & filter) != 0);
		}
	}
	//disabled field
	driver->setMaterial(matManager.mBackLine);
	{
		/*float cv[4] = {0.0f, 0.0f, 1.0f, 1.0f};*/
		unsigned int filter = 0x1;
		for (int i = 0; i < 7; ++i, filter <<= 1) {
			if (dField.disabled_field & filter) {
				driver->draw3DLine(matManager.vFieldMzone[0][i][0].Pos, matManager.vFieldMzone[0][i][3].Pos, 0xffffffff);
				driver->draw3DLine(matManager.vFieldMzone[0][i][1].Pos, matManager.vFieldMzone[0][i][2].Pos, 0xffffffff);
			}
		}
		filter = 0x100;
		for (int i = 0; i < 8; ++i, filter <<= 1) {
			if (dField.disabled_field & filter) {
				driver->draw3DLine(matManager.vFieldSzone[0][i][rule][0].Pos, matManager.vFieldSzone[0][i][rule][3].Pos, 0xffffffff);
				driver->draw3DLine(matManager.vFieldSzone[0][i][rule][1].Pos, matManager.vFieldSzone[0][i][rule][2].Pos, 0xffffffff);
			}
		}
		filter = 0x10000;
		for (int i = 0; i < 7; ++i, filter <<= 1) {
			if (dField.disabled_field & filter) {
				driver->draw3DLine(matManager.vFieldMzone[1][i][0].Pos, matManager.vFieldMzone[1][i][3].Pos, 0xffffffff);
				driver->draw3DLine(matManager.vFieldMzone[1][i][1].Pos, matManager.vFieldMzone[1][i][2].Pos, 0xffffffff);
			}
		}
		filter = 0x1000000;
		for (int i = 0; i < 8; ++i, filter <<= 1) {
			if (dField.disabled_field & filter) {
				driver->draw3DLine(matManager.vFieldSzone[1][i][rule][0].Pos, matManager.vFieldSzone[1][i][rule][3].Pos, 0xffffffff);
				driver->draw3DLine(matManager.vFieldSzone[1][i][rule][1].Pos, matManager.vFieldSzone[1][i][rule][2].Pos, 0xffffffff);
			}
		}
	}
	//current sel
	if (dField.hovered_location != 0 && dField.hovered_location != 2 && dField.hovered_location != POSITION_HINT
		&& !(dInfo.duel_rule < 4 && dField.hovered_location == LOCATION_MZONE && dField.hovered_sequence > 4)
		&& !(dInfo.duel_rule >= 4 && dField.hovered_location == LOCATION_SZONE && dField.hovered_sequence > 5)) {
		if(gameConf.modern_ui)
			matManager.mSelField.DiffuseColor = 84u << 24;
		irr::video::S3DVertex* vertex = 0;
		if (dField.hovered_location == LOCATION_DECK)
			vertex = matManager.vFieldDeck[dField.hovered_controler];
		else if (dField.hovered_location == LOCATION_MZONE) {
			vertex = matManager.vFieldMzone[dField.hovered_controler][dField.hovered_sequence];
			ClientCard* pcard = dField.mzone[dField.hovered_controler][dField.hovered_sequence];
			if(pcard && pcard->type & TYPE_LINK) {
				DrawLinkedZones(pcard);
			}
		} else if (dField.hovered_location == LOCATION_SZONE) {
			vertex = matManager.vFieldSzone[dField.hovered_controler][dField.hovered_sequence][rule];
			ClientCard* pcard = dField.szone[dField.hovered_controler][dField.hovered_sequence];
			if(pcard && pcard->link_marker) {
				DrawSpellLinkedZones(pcard);
			}
		}
		else if (dField.hovered_location == LOCATION_GRAVE)
			vertex = matManager.vFieldGrave[dField.hovered_controler][rule];
		else if (dField.hovered_location == LOCATION_REMOVED)
			vertex = matManager.vFieldRemove[dField.hovered_controler][rule];
		else if (dField.hovered_location == LOCATION_EXTRA)
			vertex = matManager.vFieldExtra[dField.hovered_controler];
		if(vertex && gameConf.modern_ui) {
			const float inset = 0.018f;
			const float x1 = std::min(vertex[0].Pos.X, vertex[1].Pos.X) + inset;
			const float x2 = std::max(vertex[0].Pos.X, vertex[1].Pos.X) - inset;
			const float y1 = std::min(vertex[0].Pos.Y, vertex[2].Pos.Y) + inset;
			const float y2 = std::max(vertex[0].Pos.Y, vertex[2].Pos.Y) - inset;
			const float z = vertex[0].Pos.Z + 0.004f;
			if(x2 > x1 && y2 > y1) {
				irr::video::SMaterial glassMat;
				glassMat.Lighting = false;
				glassMat.ZWriteEnable = irr::video::EZW_OFF;
				glassMat.BackfaceCulling = false;
				glassMat.MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;
				driver->setMaterial(glassMat);

				// 极简亮白玻璃底面 + 轻盈内缘高光 + 清晰亮白细边框
				const irr::video::SColor fillCol(36, 248, 250, 252);
				irr::video::S3DVertex fillVerts[4] = {
					irr::video::S3DVertex(x1, y1, z, 0, 0, 1, fillCol, 0, 0),
					irr::video::S3DVertex(x2, y1, z, 0, 0, 1, fillCol, 0, 0),
					irr::video::S3DVertex(x1, y2, z, 0, 0, 1, fillCol, 0, 0),
					irr::video::S3DVertex(x2, y2, z, 0, 0, 1, fillCol, 0, 0)
				};
				driver->drawVertexPrimitiveList(fillVerts, 4, matManager.iRectangle, 2);

				const float rim = 0.032f;
				if(x2 - x1 > rim * 2.0f && y2 - y1 > rim * 2.0f) {
					const irr::video::SColor rimCol(28, 255, 255, 255);
					auto drawBand = [&](float bx1, float by1, float bx2, float by2) {
						irr::video::S3DVertex bv[4] = {
							irr::video::S3DVertex(bx1, by1, z, 0, 0, 1, rimCol, 0, 0),
							irr::video::S3DVertex(bx2, by1, z, 0, 0, 1, rimCol, 0, 0),
							irr::video::S3DVertex(bx1, by2, z, 0, 0, 1, rimCol, 0, 0),
							irr::video::S3DVertex(bx2, by2, z, 0, 0, 1, rimCol, 0, 0)
						};
						driver->drawVertexPrimitiveList(bv, 4, matManager.iRectangle, 2);
					};
					drawBand(x1, y1, x2, y1 + rim);
					drawBand(x1, y2 - rim, x2, y2);
					drawBand(x1, y1 + rim, x1 + rim, y2 - rim);
					drawBand(x2 - rim, y1 + rim, x2, y2 - rim);
				}

				irr::video::SMaterial lineMat = matManager.mOutLine;
				lineMat.ZWriteEnable = irr::video::EZW_OFF;
				driver->setMaterial(lineMat);
				const irr::video::SColor edgeCol(218, 248, 250, 252);
				const irr::core::vector3df p0(x1, y1, z + 0.001f);
				const irr::core::vector3df p1(x2, y1, z + 0.001f);
				const irr::core::vector3df p2(x2, y2, z + 0.001f);
				const irr::core::vector3df p3(x1, y2, z + 0.001f);
				driver->draw3DLine(p0, p1, edgeCol);
				driver->draw3DLine(p1, p2, edgeCol);
				driver->draw3DLine(p2, p3, edgeCol);
				driver->draw3DLine(p3, p0, edgeCol);
			}
		} else if(vertex) {
			selFieldAlpha += selFieldDAlpha;
			if (selFieldAlpha <= 5) {
				selFieldAlpha = 5;
				selFieldDAlpha = 10;
			}
			if (selFieldAlpha >= 205) {
				selFieldAlpha = 205;
				selFieldDAlpha = -10;
			}
			matManager.mSelField.AmbientColor = 0xffffffff;
			matManager.mSelField.DiffuseColor = (irr::u32)selFieldAlpha << 24;
			driver->setMaterial(matManager.mSelField);
			driver->drawVertexPrimitiveList(vertex, 4, matManager.iRectangle, 2);
		}
	}
}
void Game::DrawLinkedZones(ClientCard* pcard) {
	auto mark = pcard->link_marker;
	ClientCard* pcard2;
	if (dField.hovered_sequence < 5) {
		if (mark & LINK_MARKER_LEFT && dField.hovered_sequence > 0) {
			pcard2 = dField.mzone[dField.hovered_controler][dField.hovered_sequence - 1];
			CheckMutual(pcard2, LINK_MARKER_RIGHT);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][dField.hovered_sequence - 1], 4, matManager.iRectangle, 2);
		}
		if (mark & LINK_MARKER_RIGHT && dField.hovered_sequence < 4) {
			pcard2 = dField.mzone[dField.hovered_controler][dField.hovered_sequence + 1];
			CheckMutual(pcard2, LINK_MARKER_LEFT);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][dField.hovered_sequence + 1], 4, matManager.iRectangle, 2);
		}
		if (dInfo.duel_rule >= 4) {
			if ((mark & LINK_MARKER_TOP_LEFT && dField.hovered_sequence == 2)
				|| (mark & LINK_MARKER_TOP && dField.hovered_sequence == 1)
				|| (mark & LINK_MARKER_TOP_RIGHT && dField.hovered_sequence == 0)) {
				int arrow = (dField.hovered_sequence == 2) ? LINK_MARKER_BOTTOM_RIGHT : (dField.hovered_sequence == 1) ? LINK_MARKER_BOTTOM : LINK_MARKER_BOTTOM_LEFT;
				pcard2 = dField.mzone[dField.hovered_controler][5];
				if (!pcard2) {
					pcard2 = dField.mzone[1 - dField.hovered_controler][6];
					arrow = (dField.hovered_sequence == 2) ? LINK_MARKER_TOP_LEFT : (dField.hovered_sequence == 1) ? LINK_MARKER_TOP : LINK_MARKER_TOP_RIGHT;
				}
				CheckMutual(pcard2, arrow);
				driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][5], 4, matManager.iRectangle, 2);
			}
			if ((mark & LINK_MARKER_TOP_LEFT && dField.hovered_sequence == 4)
				|| (mark & LINK_MARKER_TOP && dField.hovered_sequence == 3)
				|| (mark & LINK_MARKER_TOP_RIGHT && dField.hovered_sequence == 2)) {
				int arrow = (dField.hovered_sequence == 4) ? LINK_MARKER_BOTTOM_RIGHT : (dField.hovered_sequence == 3) ? LINK_MARKER_BOTTOM : LINK_MARKER_BOTTOM_LEFT;
				pcard2 = dField.mzone[dField.hovered_controler][6];
				if (!pcard2) {
					pcard2 = dField.mzone[1 - dField.hovered_controler][5];
					arrow = (dField.hovered_sequence == 4) ? LINK_MARKER_TOP_LEFT : (dField.hovered_sequence == 3) ? LINK_MARKER_TOP : LINK_MARKER_TOP_RIGHT;
				}
				CheckMutual(pcard2, arrow);
				driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][6], 4, matManager.iRectangle, 2);
			}
		}
	} else {
		int swap = (dField.hovered_sequence == 5) ? 0 : 2;
		if (mark & LINK_MARKER_BOTTOM_LEFT) {
			pcard2 = dField.mzone[dField.hovered_controler][0 + swap];
			CheckMutual(pcard2, LINK_MARKER_TOP_RIGHT);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][0 + swap], 4, matManager.iRectangle, 2);
		}
		if (mark & LINK_MARKER_BOTTOM) {
			pcard2 = dField.mzone[dField.hovered_controler][1 + swap];
			CheckMutual(pcard2, LINK_MARKER_TOP);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][1 + swap], 4, matManager.iRectangle, 2);
		}
		if (mark & LINK_MARKER_BOTTOM_RIGHT) {
			pcard2 = dField.mzone[dField.hovered_controler][2 + swap];
			CheckMutual(pcard2, LINK_MARKER_TOP_LEFT);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][2 + swap], 4, matManager.iRectangle, 2);
		}
		if (mark & LINK_MARKER_TOP_LEFT) {
			pcard2 = dField.mzone[1 - dField.hovered_controler][4 - swap];
			CheckMutual(pcard2, LINK_MARKER_TOP_LEFT);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[1 - dField.hovered_controler][4 - swap], 4, matManager.iRectangle, 2);
		}
		if (mark & LINK_MARKER_TOP) {
			pcard2 = dField.mzone[1 - dField.hovered_controler][3 - swap];
			CheckMutual(pcard2, LINK_MARKER_TOP);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[1 - dField.hovered_controler][3 - swap], 4, matManager.iRectangle, 2);
		}
		if (mark & LINK_MARKER_TOP_RIGHT) {
			pcard2 = dField.mzone[1 - dField.hovered_controler][2 - swap];
			CheckMutual(pcard2, LINK_MARKER_TOP_RIGHT);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[1 - dField.hovered_controler][2 - swap], 4, matManager.iRectangle, 2);
		}
	}
}
void Game::DrawSpellLinkedZones(ClientCard* pcard) {
	int mark = pcard->link_marker;
	if (dField.hovered_sequence < 5) {
		if ((mark & LINK_MARKER_TOP_LEFT) && dField.hovered_sequence > 0) {
			CheckMutual(0, 0);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][dField.hovered_sequence - 1], 4, matManager.iRectangle, 2);
		}
		if (mark & LINK_MARKER_TOP) {
			CheckMutual(0, 0);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][dField.hovered_sequence], 4, matManager.iRectangle, 2);
		}
		if ((mark & LINK_MARKER_TOP_RIGHT) && dField.hovered_sequence < 4) {
			CheckMutual(0, 0);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][dField.hovered_sequence + 1], 4, matManager.iRectangle, 2);
		}
	}
}
void Game::CheckMutual(ClientCard* pcard, int mark) {
	matManager.mSelField.AmbientColor = 0xff0261a2;
	driver->setMaterial(matManager.mSelField);
	if (pcard && pcard->type & TYPE_LINK && pcard->link_marker & mark) {
		matManager.mSelField.AmbientColor = 0xff009900;
		driver->setMaterial(matManager.mSelField);
	}
}
void Game::DrawCards() {
	for(int p = 0; p < 2; ++p) {
		for(auto it = dField.mzone[p].begin(); it != dField.mzone[p].end(); ++it)
			if(*it)
				DrawCard(*it);
		for(auto it = dField.szone[p].begin(); it != dField.szone[p].end(); ++it)
			if(*it)
				DrawCard(*it);
		for(auto it = dField.deck[p].begin(); it != dField.deck[p].end(); ++it)
			DrawCard(*it);
		for(auto it = dField.hand[p].begin(); it != dField.hand[p].end(); ++it)
			DrawCard(*it);
		for(auto it = dField.grave[p].begin(); it != dField.grave[p].end(); ++it)
			DrawCard(*it);
		for(auto it = dField.remove[p].begin(); it != dField.remove[p].end(); ++it)
			DrawCard(*it);
		for(auto it = dField.extra[p].begin(); it != dField.extra[p].end(); ++it)
			DrawCard(*it);
	}
	for (auto cit = dField.overlay_cards.begin(); cit != dField.overlay_cards.end(); ++cit) {
		auto pcard = (*cit);
		auto olcard = pcard->overlayTarget;
		if (pcard->aniFrame) {
			DrawCard(pcard);
		}
		else if (olcard && olcard->location == LOCATION_MZONE) {
			if (pcard->sequence < MAX_LAYER_COUNT) {
				DrawCard(pcard);
			}
		}
		else {
			DrawCard(pcard);
		}
	}
}
void Game::DrawCard(ClientCard* pcard) {
	if(pcard->aniFrame) {
		if(pcard->is_moving) {
			pcard->curPos += pcard->dPos;
			pcard->curRot += pcard->dRot;
			pcard->mTransform.setTranslation(pcard->curPos);
			pcard->mTransform.setRotationRadians(pcard->curRot);
		}
		if(pcard->is_fading)
			pcard->curAlpha += pcard->dAlpha;
		pcard->aniFrame--;
		if(pcard->aniFrame == 0) {
			pcard->is_moving = false;
			pcard->is_fading = false;
			pcard->chain_code = 0;
		}
	}
	matManager.mCard.AmbientColor = 0xffffffff;
	matManager.mCard.DiffuseColor = (pcard->curAlpha << 24) | 0xffffff;
	driver->setTransform(irr::video::ETS_WORLD, pcard->mTransform);
	auto m22 = pcard->mTransform(2, 2);
	if(m22 > -0.99 || pcard->is_moving) {
		auto code = pcard->code;
		if (code == 0 && pcard->is_moving)
			code = pcard->chain_code;
		matManager.mCard.setTexture(0, imageManager.GetTexture(code));
		driver->setMaterial(matManager.mCard);
		driver->drawVertexPrimitiveList(matManager.vCardFront, 4, matManager.iRectangle, 2);
	}
	if(m22 < 0.99 || pcard->is_moving) {
		matManager.mCard.setTexture(0, imageManager.tCover[pcard->controler]);
		driver->setMaterial(matManager.mCard);
		driver->drawVertexPrimitiveList(matManager.vCardBack, 4, matManager.iRectangle, 2);
	}
	if(pcard->is_moving)
		return;
	if(pcard->is_selectable && (pcard->location & 0xe)) {
		if((pcard->location == LOCATION_HAND && pcard->code) || ((pcard->location & 0xc) && (pcard->position & POS_FACEUP)))
			DrawSelectionLine(matManager.vCardOutline, !pcard->is_selected, 0xffffff00);
		else
			DrawSelectionLine(matManager.vCardOutliner, !pcard->is_selected, 0xffffff00);
	}
	if(pcard->is_highlighting) {
		if((pcard->location == LOCATION_HAND && pcard->code) || ((pcard->location & 0xc) && (pcard->position & POS_FACEUP)))
			DrawSelectionLine(matManager.vCardOutline, true, 0xff00ffff);
		else
			DrawSelectionLine(matManager.vCardOutliner, true, 0xff00ffff);
	}
	irr::core::matrix4 im;
	im.setTranslation(pcard->curPos);
	driver->setTransform(irr::video::ETS_WORLD, im);
	if(pcard->is_showequip) {
		matManager.mTexture.setTexture(0, imageManager.tEquip);
		driver->setMaterial(matManager.mTexture);
		driver->drawVertexPrimitiveList(matManager.vSymbol, 4, matManager.iRectangle, 2);
	} else if(pcard->is_showtarget) {
		matManager.mTexture.setTexture(0, imageManager.tTarget);
		driver->setMaterial(matManager.mTexture);
		driver->drawVertexPrimitiveList(matManager.vSymbol, 4, matManager.iRectangle, 2);
	} else if(pcard->is_showchaintarget) {
		matManager.mTexture.setTexture(0, imageManager.tChainTarget);
		driver->setMaterial(matManager.mTexture);
		driver->drawVertexPrimitiveList(matManager.vSymbol, 4, matManager.iRectangle, 2);
	} else if((pcard->status & (STATUS_DISABLED | STATUS_FORBIDDEN))
		&& (pcard->location & LOCATION_ONFIELD) && (pcard->position & POS_FACEUP)) {
		matManager.mTexture.setTexture(0, imageManager.tNegated);
		driver->setMaterial(matManager.mTexture);
		driver->drawVertexPrimitiveList(matManager.vNegate, 4, matManager.iRectangle, 2);
	}
	if((pcard->cmdFlag & COMMAND_ATTACK) && !gameConf.modern_ui) {
		matManager.mTexture.setTexture(0, imageManager.tAttack);
		driver->setMaterial(matManager.mTexture);
		irr::core::matrix4 atk;
		atk.setTranslation(pcard->curPos + irr::core::vector3df(0, (pcard->controler == 0 ? -1 : 1) * (atkdy / 4.0f + 0.35f), 0.05f));
		atk.setRotationRadians(irr::core::vector3df(0, 0, pcard->controler == 0 ? 0 : 3.1415926f));
		driver->setTransform(irr::video::ETS_WORLD, atk);
		driver->drawVertexPrimitiveList(matManager.vSymbol, 4, matManager.iRectangle, 2);
	}
	if(mainGame->chkEnablePScale->isChecked() && (pcard->type & TYPE_PENDULUM) && ((pcard->location & LOCATION_SZONE) && (pcard->sequence == 0 || pcard->sequence == 6))) {
		int scale = pcard->lscale;
		if(scale >= 0 && scale <= 13 && imageManager.tLScale[scale]) {
			matManager.mTexture.setTexture(0, imageManager.tLScale[scale]);
			driver->setMaterial(matManager.mTexture);
			driver->drawVertexPrimitiveList(matManager.vPScale, 4, matManager.iRectangle, 2);
		}
	}
	if(mainGame->chkEnablePScale->isChecked() && (pcard->type & TYPE_PENDULUM) && ((pcard->location & LOCATION_SZONE) && (pcard->sequence == 4 || pcard->sequence == 7))) {
		int scale2 = pcard->rscale;
		if(scale2 >= 0 && scale2 <= 13 && imageManager.tRScale[scale2]) {
			matManager.mTexture.setTexture(0, imageManager.tRScale[scale2]);
			driver->setMaterial(matManager.mTexture);
			driver->drawVertexPrimitiveList(matManager.vPScale, 4, matManager.iRectangle, 2);
		}
	}
}
template<typename T>
void Game::DrawShadowText(irr::gui::CGUITTFont* font, const T& text, const irr::core::rect<irr::s32>& position, const irr::core::rect<irr::s32>& padding,
			irr::video::SColor color, irr::video::SColor shadowcolor, bool hcenter, bool vcenter, const irr::core::rect<irr::s32>* clip) {
	irr::core::rect<irr::s32> shadowposition = irr::core::recti(position.UpperLeftCorner.X - padding.UpperLeftCorner.X, position.UpperLeftCorner.Y - padding.UpperLeftCorner.Y, 
										   position.LowerRightCorner.X - padding.LowerRightCorner.X, position.LowerRightCorner.Y - padding.LowerRightCorner.Y);
	font->drawUstring(text, shadowposition, shadowcolor, hcenter, vcenter, clip);
	font->drawUstring(text, position, color, hcenter, vcenter, clip);
}
void Game::DrawMisc() {
	static irr::core::vector3df act_rot(0, 0, 0);
	int rule = (dInfo.duel_rule >= 4) ? 1 : 0;
	irr::core::matrix4 im, ic, it, ig;
	act_rot.Z += 0.02f;
	im.setRotationRadians(act_rot);
	matManager.mTexture.setTexture(0, imageManager.tAct);
	driver->setMaterial(matManager.mTexture);
	for(int player = 0; player < 2; ++player) {
		if(dField.deck_act[player]) {
			im.setTranslation(irr::core::vector3df((matManager.vFieldDeck[player][0].Pos.X + matManager.vFieldDeck[player][1].Pos.X) / 2,
				(matManager.vFieldDeck[player][0].Pos.Y + matManager.vFieldDeck[player][2].Pos.Y) / 2, dField.deck[player].size() * 0.01f + 0.02f));
			driver->setTransform(irr::video::ETS_WORLD, im);
			driver->drawVertexPrimitiveList(matManager.vActivate, 4, matManager.iRectangle, 2);
		}
		if(dField.grave_act[player]) {
			im.setTranslation(irr::core::vector3df((matManager.vFieldGrave[player][rule][0].Pos.X + matManager.vFieldGrave[player][rule][1].Pos.X) / 2,
				(matManager.vFieldGrave[player][rule][0].Pos.Y + matManager.vFieldGrave[player][rule][2].Pos.Y) / 2, dField.grave[player].size() * 0.01f + 0.02f));
			driver->setTransform(irr::video::ETS_WORLD, im);
			driver->drawVertexPrimitiveList(matManager.vActivate, 4, matManager.iRectangle, 2);
		}
		if(dField.remove_act[player]) {
			im.setTranslation(irr::core::vector3df((matManager.vFieldRemove[player][rule][0].Pos.X + matManager.vFieldRemove[player][rule][1].Pos.X) / 2,
				(matManager.vFieldRemove[player][rule][0].Pos.Y + matManager.vFieldRemove[player][rule][2].Pos.Y) / 2, dField.remove[player].size() * 0.01f + 0.02f));
			driver->setTransform(irr::video::ETS_WORLD, im);
			driver->drawVertexPrimitiveList(matManager.vActivate, 4, matManager.iRectangle, 2);
		}
		if(dField.extra_act[player]) {
			im.setTranslation(irr::core::vector3df((matManager.vFieldExtra[player][0].Pos.X + matManager.vFieldExtra[player][1].Pos.X) / 2,
				(matManager.vFieldExtra[player][0].Pos.Y + matManager.vFieldExtra[player][2].Pos.Y) / 2, dField.extra[player].size() * 0.01f + 0.02f));
			driver->setTransform(irr::video::ETS_WORLD, im);
			driver->drawVertexPrimitiveList(matManager.vActivate, 4, matManager.iRectangle, 2);
		}
		if(dField.pzone_act[player]) {
			int seq = dInfo.duel_rule >= 4 ? 0 : 6;
			im.setTranslation(irr::core::vector3df((matManager.vFieldSzone[player][seq][rule][0].Pos.X + matManager.vFieldSzone[player][seq][rule][1].Pos.X) / 2,
				(matManager.vFieldSzone[player][seq][rule][0].Pos.Y + matManager.vFieldSzone[player][seq][rule][2].Pos.Y) / 2, 0.03f));
			driver->setTransform(irr::video::ETS_WORLD, im);
			driver->drawVertexPrimitiveList(matManager.vActivate, 4, matManager.iRectangle, 2);
		}
	}
	if(dField.conti_act) {
		irr::core::vector3df pos = irr::core::vector3df((matManager.vFieldContiAct[0].X + matManager.vFieldContiAct[1].X) / 2,
			(matManager.vFieldContiAct[0].Y + matManager.vFieldContiAct[2].Y) / 2, 0);
		im.setRotationRadians(irr::core::vector3df(0, 0, 0));
		for(auto cit = dField.conti_cards.begin(); cit != dField.conti_cards.end(); ++cit) {
			im.setTranslation(pos);
			driver->setTransform(irr::video::ETS_WORLD, im);
			matManager.mCard.setTexture(0, imageManager.GetTexture((*cit)->code));
			driver->setMaterial(matManager.mCard);
			driver->drawVertexPrimitiveList(matManager.vCardFront, 4, matManager.iRectangle, 2);
			pos.Z += 0.03f;
		}
		im.setTranslation(pos);
		im.setRotationRadians(act_rot);
		driver->setTransform(irr::video::ETS_WORLD, im);
		driver->setMaterial(matManager.mTexture);
		driver->drawVertexPrimitiveList(matManager.vActivate, 4, matManager.iRectangle, 2);
	}
	if(dField.chains.size() > 1 || gameConf.draw_single_chain) {
		for(size_t i = 0; i < dField.chains.size(); ++i) {
			if(dField.chains[i].solved)
				break;
			const bool isSelf = (dField.chains[i].controler == 0);
			const bool isTopChain = (i + 1 == dField.chains.size() || dField.chains[i + 1].solved);
			const irr::f32 chainScale = gameConf.modern_ui ? (isTopChain ? 1.08f : 0.98f) : 1.0f;
			const irr::f32 numScale = gameConf.modern_ui ? (isTopChain ? 0.64f : 0.59f) : 0.6f;

			const irr::video::SColor chainCol = gameConf.modern_ui
				? (isSelf
					? (isTopChain ? irr::video::SColor(255, 56, 189, 248) : irr::video::SColor(255, 56, 189, 248))
					: (isTopChain ? irr::video::SColor(255, 251, 90, 104) : irr::video::SColor(255, 251, 90, 104)))
				: irr::video::SColor(0xffffff00);
			const irr::video::SColor numCol = gameConf.modern_ui
				? (isSelf ? irr::video::SColor(255, 240, 249, 255) : irr::video::SColor(255, 255, 241, 242))
				: irr::video::SColor(0xffffff00);

			irr::core::matrix4 rotMat, scaleMat;
			rotMat.setRotationRadians(act_rot);
			scaleMat.setScale(irr::core::vector3df(chainScale, chainScale, 1.0f));
			ic = rotMat * scaleMat;
			ic.setTranslation(dField.chains[i].chain_pos);
			matManager.mTRTexture.setTexture(0, imageManager.tChain);
			matManager.mTRTexture.AmbientColor = chainCol;
			driver->setMaterial(matManager.mTRTexture);
			driver->setTransform(irr::video::ETS_WORLD, ic);
			driver->drawVertexPrimitiveList(matManager.vSymbol, 4, matManager.iRectangle, 2);

			irr::core::vector3df numPos = dField.chains[i].chain_pos;
			numPos.Z += 0.01f;
			it.makeIdentity();
			it.setScale(irr::core::vector3df(numScale, numScale, 1.0f));
			it.setTranslation(numPos);
			matManager.mTRTexture.setTexture(0, imageManager.tNumber);
			matManager.mTRTexture.AmbientColor = numCol;
			matManager.vChainNum[0].TCoords = irr::core::vector2df(0.2f * (i % 5), 0.25f * (i / 5));
			matManager.vChainNum[1].TCoords = irr::core::vector2df(0.2f * (i % 5 + 1), 0.25f * (i / 5));
			matManager.vChainNum[2].TCoords = irr::core::vector2df(0.2f * (i % 5), 0.25f * (i / 5 + 1));
			matManager.vChainNum[3].TCoords = irr::core::vector2df(0.2f * (i % 5 + 1), 0.25f * (i / 5 + 1));
			driver->setMaterial(matManager.mTRTexture);
			driver->setTransform(irr::video::ETS_WORLD, it);
			driver->drawVertexPrimitiveList(matManager.vChainNum, 4, matManager.iRectangle, 2);
		}
		matManager.mTRTexture.AmbientColor = 0xffffffff;
	}
	if(dField.cant_check_grave) {
		matManager.mTexture.setTexture(0, imageManager.tNegated);
		driver->setMaterial(matManager.mTexture);
		ig.setTranslation(irr::core::vector3df((matManager.vFieldGrave[0][rule][0].Pos.X + matManager.vFieldGrave[0][rule][1].Pos.X) / 2,
			(matManager.vFieldGrave[0][rule][0].Pos.Y + matManager.vFieldGrave[0][rule][2].Pos.Y) / 2, dField.grave[0].size() * 0.01f + 0.02f));
		driver->setTransform(irr::video::ETS_WORLD, ig);
		driver->drawVertexPrimitiveList(matManager.vNegate, 4, matManager.iRectangle, 2);
		ig.setTranslation(irr::core::vector3df((matManager.vFieldGrave[1][rule][0].Pos.X + matManager.vFieldGrave[1][rule][1].Pos.X) / 2,
			(matManager.vFieldGrave[1][rule][0].Pos.Y + matManager.vFieldGrave[1][rule][2].Pos.Y) / 2, dField.grave[1].size() * 0.01f + 0.02f));
		driver->setTransform(irr::video::ETS_WORLD, ig);
		driver->drawVertexPrimitiveList(matManager.vNegate, 4, matManager.iRectangle, 2);
	}
	//finish button
	if(btnCancelOrFinish->isVisible() && dField.select_ready)
		DrawSelectionLine(btnCancelOrFinish, 2, 0xffffff00);
	if(btnLeaveGame->isVisible() && dField.tag_teammate_surrender)
		DrawSelectionLine(btnLeaveGame, 2, 0xffffff00);
	//lp bar
	bool isP0Turn = (dInfo.turn % 2 && dInfo.isFirst && !dInfo.is_swapped) || (!(dInfo.turn % 2) && !dInfo.isFirst && !dInfo.is_swapped) || (!(dInfo.turn % 2) && dInfo.isFirst && dInfo.is_swapped) || (dInfo.turn % 2 && !dInfo.isFirst && dInfo.is_swapped);
	if(gameConf.modern_ui) {
		auto DrawHudPill = [&](const irr::core::recti& rc, int rad, irr::video::SColor fill, irr::video::SColor border) {
			int w = rc.getWidth(), h = rc.getHeight();
			if(w <= 0 || h <= 0) return;
			int r = std::min(rad, std::min(w / 2, h / 2));
			bool hasB = (border.getAlpha() > 0);
			bool hasF = (fill.getAlpha() > 0);
			int x1 = rc.UpperLeftCorner.X, y1 = rc.UpperLeftCorner.Y;
			int x2 = rc.LowerRightCorner.X, y2 = rc.LowerRightCorner.Y;
			if(r <= 1) {
				if(hasF) driver->draw2DRectangle(fill, rc);
				if(hasB) driver->draw2DRectangleOutline(rc, border);
				return;
			}
			float rf = (float)r, inRf = (float)(r - 1);
			for(int i = 0; i < r; ++i) {
				float dy = (rf - 0.5f) - (float)i;
				int outX = (int)floorf(rf - sqrtf(std::max(0.0f, rf * rf - dy * dy)) + 0.5f);
				int rt = y1 + i, rb = y2 - 1 - i;
				if(!hasB) {
					if(hasF && x1 + outX < x2 - outX) {
						driver->draw2DRectangle(fill, irr::core::recti(x1 + outX, rt, x2 - outX, rt + 1));
						if(rb != rt) driver->draw2DRectangle(fill, irr::core::recti(x1 + outX, rb, x2 - outX, rb + 1));
					}
				} else if(i == 0 || dy >= inRf) {
					if(x1 + outX < x2 - outX) {
						driver->draw2DRectangle(border, irr::core::recti(x1 + outX, rt, x2 - outX, rt + 1));
						if(rb != rt) driver->draw2DRectangle(border, irr::core::recti(x1 + outX, rb, x2 - outX, rb + 1));
					}
				} else {
					int inX = (int)floorf(rf - sqrtf(std::max(0.0f, inRf * inRf - dy * dy)) + 0.5f);
					if(inX <= outX) inX = outX + 1;
					driver->draw2DRectangle(border, irr::core::recti(x1 + outX, rt, x1 + inX, rt + 1));
					driver->draw2DRectangle(border, irr::core::recti(x2 - inX, rt, x2 - outX, rt + 1));
					if(rb != rt) {
						driver->draw2DRectangle(border, irr::core::recti(x1 + outX, rb, x1 + inX, rb + 1));
						driver->draw2DRectangle(border, irr::core::recti(x2 - inX, rb, x2 - outX, rb + 1));
					}
					if(hasF && x1 + inX < x2 - inX) {
						driver->draw2DRectangle(fill, irr::core::recti(x1 + inX, rt, x2 - inX, rt + 1));
						if(rb != rt) driver->draw2DRectangle(fill, irr::core::recti(x1 + inX, rb, x2 - inX, rb + 1));
					}
				}
			}
			if(y1 + r < y2 - r) {
				int b = hasB ? 1 : 0;
				if(hasF) driver->draw2DRectangle(fill, irr::core::recti(x1 + b, y1 + r, x2 - b, y2 - r));
				if(hasB) {
					driver->draw2DRectangle(border, irr::core::recti(x1, y1 + r, x1 + 1, y2 - r));
					driver->draw2DRectangle(border, irr::core::recti(x2 - 1, y1 + r, x2, y2 - r));
				}
			}
		};
		auto DrawHudCard = [&](const irr::core::recti& rc, int rad, bool active, irr::video::SColor activeCol) {
			for(int s = 3; s >= 1; --s) {
				irr::core::recti sh(rc.UpperLeftCorner.X - s, rc.UpperLeftCorner.Y - s + 2, rc.LowerRightCorner.X + s, rc.LowerRightCorner.Y + s + 2);
				DrawHudPill(sh, rad + s, irr::video::SColor(36 - s * 8, 2, 6, 16), irr::video::SColor(0, 0, 0, 0));
			}
			irr::video::SColor bg = active ? irr::video::SColor(244, 23, 35, 56) : irr::video::SColor(232, 19, 28, 44);
			irr::video::SColor bd = active ? activeCol : irr::video::SColor(195, 56, 70, 94);
			DrawHudPill(rc, rad, bg, bd);
			if(active) {
				irr::core::recti inner(rc.UpperLeftCorner.X + 1, rc.UpperLeftCorner.Y + 1, rc.LowerRightCorner.X - 1, rc.LowerRightCorner.Y - 1);
				DrawHudPill(inner, std::max(1, rad - 1), irr::video::SColor(0, 0, 0, 0), irr::video::SColor(95, activeCol.getRed(), activeCol.getGreen(), activeCol.getBlue()));
			}
		};
		auto GetHourglassTexture = [&]() -> irr::video::ITexture* {
			static irr::video::IVideoDriver* s_hgDriver = nullptr;
			static irr::video::ITexture* s_hgTex = nullptr;
			if(s_hgTex && s_hgDriver == driver)
				return s_hgTex;
			constexpr irr::u32 N = 64;
			irr::video::IImage* img = driver->createImage(irr::video::ECF_A8R8G8B8, irr::core::dimension2d<irr::u32>(N, N));
			if(!img)
				return nullptr;
			// Precompute 16-segment smooth cubic Bezier waist in first quadrant: (0.46, 0.44) -> (0, 0)
			constexpr int kCurveSteps = 16;
			float bx[kCurveSteps + 1];
			float by[kCurveSteps + 1];
			for(int i = 0; i <= kCurveSteps; ++i) {
				float t = static_cast<float>(i) / static_cast<float>(kCurveSteps);
				float u = 1.0f - t;
				bx[i] = u * u * u * 0.46f + 3.0f * u * u * t * 0.46f + 3.0f * u * t * t * 0.18f;
				by[i] = u * u * u * 0.44f + 3.0f * u * u * t * 0.20f + 3.0f * u * t * t * 0.08f;
			}
			auto sdSeg = [](float px, float py, float ax, float ay, float bxx, float byy) -> float {
				float pax = px - ax, pay = py - ay;
				float bax = bxx - ax, bay = byy - ay;
				float denom = bax * bax + bay * bay;
				float h = (denom > 1e-8f) ? std::max(0.0f, std::min(1.0f, (pax * bax + pay * bay) / denom)) : 0.0f;
				float dx = pax - bax * h;
				float dy = pay - bay * h;
				return std::sqrt(dx * dx + dy * dy);
			};
			// Exact 2D signed distance to triangle (negative inside, positive outside)
			auto sdTri = [](float px, float py, float x0, float y0, float x1, float y1, float x2, float y2) -> float {
				float e0x = x1 - x0, e0y = y1 - y0, v0x = px - x0, v0y = py - y0;
				float e1x = x2 - x1, e1y = y2 - y1, v1x = px - x1, v1y = py - y1;
				float e2x = x0 - x2, e2y = y0 - y2, v2x = px - x2, v2y = py - y2;
				auto clamp01 = [](float v) { return std::max(0.0f, std::min(1.0f, v)); };
				float t0 = clamp01((v0x * e0x + v0y * e0y) / (e0x * e0x + e0y * e0y));
				float t1 = clamp01((v1x * e1x + v1y * e1y) / (e1x * e1x + e1y * e1y));
				float t2 = clamp01((v2x * e2x + v2y * e2y) / (e2x * e2x + e2y * e2y));
				float p0x = v0x - e0x * t0, p0y = v0y - e0y * t0;
				float p1x = v1x - e1x * t1, p1y = v1y - e1y * t1;
				float p2x = v2x - e2x * t2, p2y = v2y - e2y * t2;
				float d2 = std::min(p0x * p0x + p0y * p0y, std::min(p1x * p1x + p1y * p1y, p2x * p2x + p2y * p2y));
				float s = ((e0x * e2y - e0y * e2x) >= 0.0f) ? 1.0f : -1.0f;
				float c0 = s * (v0x * e0y - v0y * e0x);
				float c1 = s * (v1x * e1y - v1y * e1x);
				float c2 = s * (v2x * e2y - v2y * e2x);
				float sign = (c0 > 0.0f && c1 > 0.0f && c2 > 0.0f) ? -1.0f : 1.0f;
				return sign * std::sqrt(d2);
			};
			constexpr float rStroke = 0.082f;
			irr::u32* pixels = static_cast<irr::u32*>(img->lock());
			if(pixels) {
				const irr::u32 stride = img->getPitch() / 4;
				for(irr::u32 py = 0; py < N; ++py) {
					for(irr::u32 px = 0; px < N; ++px) {
						float aSum = 0.0f;
						// 4x4 MSAA analytical supersampling per texel
						for(int sy = 0; sy < 4; ++sy) {
							float uy = ((static_cast<float>(py) + (sy + 0.5f) * 0.25f) / static_cast<float>(N)) * 2.0f - 1.0f;
							float ay = std::fabs(uy);
							for(int sx = 0; sx < 4; ++sx) {
								float ux = ((static_cast<float>(px) + (sx + 0.5f) * 0.25f) / static_cast<float>(N)) * 2.0f - 1.0f;
								float ax = std::fabs(ux);
								// Symmetric frame distance (strictly mirrors across both axes)
								float dFrame = std::min(
									sdSeg(ax, ay, 0.0f, 0.78f, 0.60f, 0.78f),
									sdSeg(ax, ay, 0.46f, 0.78f, 0.46f, 0.44f));
								for(int i = 0; i < kCurveSteps; ++i)
									dFrame = std::min(dFrame, sdSeg(ax, ay, bx[i], by[i], bx[i + 1], by[i + 1]));
								float aSample = (dFrame <= rStroke) ? 1.0f : 0.0f;
								// Delicate translucent sand inside upper & lower bulbs (mirror-symmetric via ax)
								if(aSample < 1.0f) {
									if(uy < 0.0f) {
										float dTop = sdTri(ax, uy, -0.27f, -0.49f, 0.27f, -0.49f, 0.0f, -0.16f);
										if(dTop <= 0.024f)
											aSample = std::max(aSample, 0.78f);
									} else {
										float dBot = sdTri(ax, uy, 0.0f, 0.36f, -0.24f, 0.63f, 0.24f, 0.63f);
										if(dBot <= 0.024f)
											aSample = std::max(aSample, 0.46f);
									}
								}
								aSum += aSample;
							}
						}
						irr::u32 alpha = static_cast<irr::u32>(std::max(0, std::min(255, static_cast<int>(aSum * (255.0f / 16.0f) + 0.5f))));
						pixels[py * stride + px] = irr::video::SColor(alpha, 255, 255, 255).color;
					}
				}
				img->unlock();
			}
			bool prevMip = driver->getTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS);
			driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, true);
			s_hgTex = driver->addTexture("hud/hourglass_sdf", img);
			driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, prevMip);
			s_hgDriver = driver;
			img->drop();
			return s_hgTex;
		};
		auto DrawHourglassIcon = [&](float cx, float cy, float quadSz, float angleRad, irr::video::SColor col) {
			irr::video::ITexture* tex = GetHourglassTexture();
			if(!tex)
				return;
			const auto screenSz = driver->getCurrentRenderTargetSize();
			if(screenSz.Width == 0 || screenSz.Height == 0)
				return;
			const float sw = static_cast<float>(screenSz.Width);
			const float sh = static_cast<float>(screenSz.Height);
			const float scx = std::floor(cx) + 0.5f;
			const float scy = std::floor(cy) + 0.5f;
			const float half = quadSz * 0.5f;
			const float c = std::cos(angleRad);
			const float s = std::sin(angleRad);
			const float lx[4] = { -half,  half, -half,  half };
			const float ly[4] = { -half, -half,  half,  half };
			const float uvs[4][2] = { {0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f} };
			irr::video::S3DVertex verts[4];
			static const irr::u16 inds[6] = { 0, 1, 2, 3, 2, 1 };
			for(int i = 0; i < 4; ++i) {
				float px = scx + lx[i] * c - ly[i] * s;
				float py = scy + lx[i] * s + ly[i] * c;
				verts[i].Pos = irr::core::vector3df(
					((px / sw) - 0.5f) * 2.0f,
					((py / sh) - 0.5f) * -2.0f,
					1.0f);
				verts[i].TCoords = irr::core::vector2df(uvs[i][0], uvs[i][1]);
				verts[i].Color = col;
			}
			const irr::core::matrix4 oldProj = driver->getTransform(irr::video::ETS_PROJECTION);
			const irr::core::matrix4 oldView = driver->getTransform(irr::video::ETS_VIEW);
			const irr::core::matrix4 oldWorld = driver->getTransform(irr::video::ETS_WORLD);
			driver->setTransform(irr::video::ETS_PROJECTION, irr::core::matrix4());
			driver->setTransform(irr::video::ETS_VIEW, irr::core::matrix4());
			driver->setTransform(irr::video::ETS_WORLD, irr::core::matrix4());
			irr::video::SMaterial mat;
			mat.Lighting = false;
			mat.ZBuffer = irr::video::ECFN_DISABLED;
			mat.ZWriteEnable = irr::video::EZW_OFF;
			mat.BackfaceCulling = false;
			mat.TextureLayer[0].Texture = tex;
			mat.TextureLayer[0].BilinearFilter = true;
			mat.TextureLayer[0].TrilinearFilter = true;
			mat.TextureLayer[0].TextureWrapU = irr::video::ETC_CLAMP_TO_EDGE;
			mat.TextureLayer[0].TextureWrapV = irr::video::ETC_CLAMP_TO_EDGE;
			mat.MaterialType = irr::video::EMT_TRANSPARENT_ALPHA_CHANNEL;
			driver->setMaterial(mat);
			driver->drawIndexedTriangleList(verts, 4, inds, 2);
			driver->setTransform(irr::video::ETS_PROJECTION, oldProj);
			driver->setTransform(irr::video::ETS_VIEW, oldView);
			driver->setTransform(irr::video::ETS_WORLD, oldWorld);
		};

		const irr::video::SColor kSelfCyan(255, 56, 189, 248);  // 新版己方冰青蓝 #38BDF8
		const irr::video::SColor kOppRose(255, 251, 90, 104);  // 方案 A 对方亮绯赤（细框/箭头） #FB5A68
		const irr::video::SColor kOppRedFill(255, 251, 90, 104); // 方案 A 对方亮绯赤（LP条/大数字） #FB5A68

		int cardRad = std::max(6, (int)(9 * yScale));
		int barRad = std::max(3, (int)(4 * yScale));
		int timeBarRad = std::max(2, (int)(3 * yScale));
		irr::core::recti cardP0 = Resize(320, 6, 618, 56);
		irr::core::recti cardTurn = Resize(626, 6, 694, 56);
		irr::core::recti cardP1 = Resize(702, 6, 1000, 56);
		DrawHudCard(cardP0, cardRad, isP0Turn, kSelfCyan);
		DrawHudCard(cardP1, cardRad, !isP0Turn, kOppRose);
		DrawHudCard(cardTurn, cardRad, false, irr::video::SColor(195, 56, 70, 94));

		bool showTimer = (!dInfo.isReplay && dInfo.player_type < 7 && dInfo.time_limit);

		// Shortened rounded LP progress bars
		irr::core::recti trackP0 = Resize(330, 33, 506, 41);
		irr::core::recti trackP1 = Resize(814, 33, 990, 41);
		DrawHudPill(trackP0, barRad, irr::video::SColor(255, 34, 46, 68), irr::video::SColor(0, 0, 0, 0));
		DrawHudPill(trackP1, barRad, irr::video::SColor(255, 34, 46, 68), irr::video::SColor(0, 0, 0, 0));
		if(dInfo.start_lp > 0) {
			auto maxLP = dInfo.isTag ? std::max(dInfo.start_lp / 2, 1) : dInfo.start_lp;
			int maxW0 = trackP0.getWidth();
			int maxW1 = trackP1.getWidth();
			if(dInfo.lp[0] > 0) {
				int w0 = (dInfo.lp[0] >= maxLP) ? maxW0 : (int)((long long)maxW0 * dInfo.lp[0] / maxLP);
				if(w0 > 0) {
					irr::video::SColor col0 = (dInfo.lp[0] > maxLP) ? irr::video::SColor(255, 52, 211, 153) : kSelfCyan;
					DrawHudPill(irr::core::recti(trackP0.UpperLeftCorner.X, trackP0.UpperLeftCorner.Y, trackP0.UpperLeftCorner.X + w0, trackP0.LowerRightCorner.Y), barRad, col0, irr::video::SColor(0, 0, 0, 0));
				}
			}
			if(dInfo.lp[1] > 0) {
				int w1 = (dInfo.lp[1] >= maxLP) ? maxW1 : (int)((long long)maxW1 * dInfo.lp[1] / maxLP);
				if(w1 > 0) {
					irr::video::SColor col1 = (dInfo.lp[1] > maxLP) ? irr::video::SColor(255, 245, 196, 105) : kOppRedFill;
					DrawHudPill(irr::core::recti(trackP1.LowerRightCorner.X - w1, trackP1.UpperLeftCorner.Y, trackP1.LowerRightCorner.X, trackP1.LowerRightCorner.Y), barRad, col1, irr::video::SColor(0, 0, 0, 0));
				}
			}
		}

		// Player names (outer top)
		if(!gameConf.hide_player_name) {
			irr::core::recti p1size = Resize(330, 10, 506, 28);
			irr::core::recti p2size = Resize(990, 10, 990, 28);
			if(!dInfo.isTag || !dInfo.tag_player[0])
				textFont->drawUstring(dInfo.hostname, p1size, 0xfff1f5f9, false, false, 0);
			else
				textFont->drawUstring(dInfo.hostname_tag, p1size, 0xfff1f5f9, false, false, 0);
			if(!dInfo.isTag || !dInfo.tag_player[1]) {
				auto cld = textFont->getDimension(dInfo.clientname);
				p2size.UpperLeftCorner.X -= cld.Width;
				textFont->drawUstring(dInfo.clientname, p2size, 0xfff1f5f9, false, false, 0);
			} else {
				auto cld = textFont->getDimension(dInfo.clientname_tag);
				p2size.UpperLeftCorner.X -= cld.Width;
				textFont->drawUstring(dInfo.clientname_tag, p2size, 0xfff1f5f9, false, false, 0);
			}
		}

		// Large borderless LP numbers (symmetric 10-unit inner margin: P0 right-aligned at X=608, P1 left-aligned at X=712)
		auto* lpBigFont = lpcFont ? lpcFont : numFont;
		int rightEdge0 = (int)(608.0f * xScale);
		int leftEdge1 = (int)(712.0f * xScale);
		int lpY1 = (int)((showTimer ? 10.0f : 8.0f) * yScale);
		int lpY2 = (int)((showTimer ? 36.0f : 54.0f) * yScale);
		int lpW0 = lpBigFont->getDimension(dInfo.strLP[0]).Width;
		irr::core::recti lpRect0(rightEdge0 - lpW0, lpY1, rightEdge0, lpY2);
		irr::core::recti lpRect1(leftEdge1, lpY1, (int)(810.0f * xScale), lpY2);
		DrawShadowText(lpBigFont, dInfo.strLP[0], lpRect0, Resize(0, 0, 0, 0), kSelfCyan, 0x00000000, false, true, 0);
		DrawShadowText(lpBigFont, dInfo.strLP[1], lpRect1, Resize(0, 0, 0, 0), kOppRedFill, 0x00000000, false, true, 0);

		// Unified timer bars + animated hourglass + timer numbers
		if(showTimer) {
			static int s_maxTimeSeen = 0;
			static int s_lastTurnForTimer = -1;
			static int s_lastTimeLimit = -1;
			if(dInfo.time_limit != s_lastTimeLimit || (dInfo.turn <= 1 && s_lastTurnForTimer > 1)) {
				s_maxTimeSeen = 0;
				s_lastTimeLimit = dInfo.time_limit;
			}
			s_lastTurnForTimer = dInfo.turn;
			int t0 = BufferIO::GetVal(dInfo.str_time_left[0]);
			int t1 = BufferIO::GetVal(dInfo.str_time_left[1]);
			int curMax = std::max(static_cast<int>(dInfo.time_limit), std::max(t0, t1));
			if(curMax > s_maxTimeSeen)
				s_maxTimeSeen = curMax;
			int timeDenom = std::max(s_maxTimeSeen, 1);

			const bool p0Ticking = (dInfo.time_player == 0);
			const bool p1Ticking = (dInfo.time_player == 1);
			auto PickTimerColor = [&](int sec, bool ticking) -> irr::video::SColor {
				if(!ticking)
					return irr::video::SColor(255, 100, 116, 139); // 非读秒方锁定沉稳灰 #64748B
				if(sec <= 59)
					return kOppRose;                                // 危急期 (≤59s)：亮绯赤 #FB5A68
				if(sec <= 119)
					return irr::video::SColor(255, 245, 196, 105); // 预警期 (60~119s)：暖琥珀金 #F5C469
				return irr::video::SColor(255, 241, 245, 249);     // 充裕期 (≥120s)：与玩家名一致的柔白 #F1F5F9
			};
			const irr::video::SColor colT0 = PickTimerColor(t0, p0Ticking);
			const irr::video::SColor colT1 = PickTimerColor(t1, p1Ticking);

			// 2.4s smooth hourglass cycle (0..0.62 upright pause, 0.62..0.90 cubic ease-in-out 180-deg flip)
			static const auto s_animStart = std::chrono::steady_clock::now();
			const float elapsedSec = std::chrono::duration<float>(std::chrono::steady_clock::now() - s_animStart).count();
			const float cyclePhase = std::fmod(elapsedSec, 2.4f) / 2.4f;
			float activeAngle = 0.0f;
			if(cyclePhase >= 0.62f && cyclePhase < 0.90f) {
				float u = (cyclePhase - 0.62f) / 0.28f;
				float ease = (u < 0.5f) ? (4.0f * u * u * u) : (1.0f - std::pow(-2.0f * u + 2.0f, 3.0f) * 0.5f);
				activeAngle = ease * 3.14159265f;
			} else if(cyclePhase >= 0.90f) {
				activeAngle = 3.14159265f;
			}

			auto* tmFont = textFont ? textFont : numFont;
			const int tmY1 = (int)(37.0f * yScale);
			const int tmY2 = (int)(53.0f * yScale);
			const float tmCy = (tmY1 + tmY2) * 0.5f;
			const int barH = std::max(3, (int)(5.0f * yScale + 0.5f));
			const int barTop = static_cast<int>(tmCy - barH * 0.5f + 0.5f);
			const int barBot = barTop + barH;
			const int tmFontH = tmFont ? static_cast<int>(tmFont->getDimension(L"0").Height) : static_cast<int>(14.0f * yScale);
			// SDF hourglass spans ~86% of quad height; size quad so visible height matches digit cap-height
			const float hgSz = std::max(11.0f, static_cast<float>(tmFontH) * 0.68f);
			const float hgGap = std::max(3.5f, 4.5f * xScale);
			const float barGap = std::max(5.0f, 6.5f * xScale);

			// Lock hourglass & timer bar positions using fixed 3-digit slot width so digits never shift them
			const int tmSlotW = std::max(1, static_cast<int>(tmFont->getDimension(L"888").Width));
			int tmW0 = tmFont->getDimension(dInfo.str_time_left[0]).Width;
			int tmW1 = tmFont->getDimension(dInfo.str_time_left[1]).Width;
			irr::core::recti tmRect0(rightEdge0 - tmW0, tmY1, rightEdge0, tmY2);
			irr::core::recti tmRect1(leftEdge1, tmY1, leftEdge1 + tmW1 + 4, tmY2);

			const float hgCx0 = static_cast<float>(rightEdge0 - tmSlotW) - hgGap - hgSz * 0.5f;
			const float hgCx1 = static_cast<float>(leftEdge1 + tmSlotW) + hgGap + hgSz * 0.5f;
			const int barLeft0 = static_cast<int>(514.0f * xScale);
			const int barRight0 = std::max(barLeft0 + 8, std::min(static_cast<int>(568.0f * xScale), static_cast<int>(hgCx0 - hgSz * 0.5f - barGap)));
			const int barRight1 = static_cast<int>(806.0f * xScale);
			const int barLeft1 = std::min(barRight1 - 8, std::max(static_cast<int>(752.0f * xScale), static_cast<int>(hgCx1 + hgSz * 0.5f + barGap)));

			irr::core::recti tTrack0(barLeft0, barTop, barRight0, barBot);
			irr::core::recti tTrack1(barLeft1, barTop, barRight1, barBot);
			DrawHudPill(tTrack0, timeBarRad, irr::video::SColor(255, 32, 42, 60), irr::video::SColor(0, 0, 0, 0));
			DrawHudPill(tTrack1, timeBarRad, irr::video::SColor(255, 32, 42, 60), irr::video::SColor(0, 0, 0, 0));
			if(t0 > 0) {
				int tw0 = std::min(tTrack0.getWidth(), (int)((long long)tTrack0.getWidth() * t0 / timeDenom));
				if(tw0 > 0)
					DrawHudPill(irr::core::recti(tTrack0.LowerRightCorner.X - tw0, tTrack0.UpperLeftCorner.Y, tTrack0.LowerRightCorner.X, tTrack0.LowerRightCorner.Y), timeBarRad, colT0, irr::video::SColor(0, 0, 0, 0));
			}
			if(t1 > 0) {
				int tw1 = std::min(tTrack1.getWidth(), (int)((long long)tTrack1.getWidth() * t1 / timeDenom));
				if(tw1 > 0)
					DrawHudPill(irr::core::recti(tTrack1.UpperLeftCorner.X, tTrack1.UpperLeftCorner.Y, tTrack1.UpperLeftCorner.X + tw1, tTrack1.LowerRightCorner.Y), timeBarRad, colT1, irr::video::SColor(0, 0, 0, 0));
			}

			DrawHourglassIcon(hgCx0, tmCy, hgSz, (p0Ticking && t0 > 0) ? activeAngle : 0.0f, colT0);
			DrawHourglassIcon(hgCx1, tmCy, hgSz, (p1Ticking && t1 > 0) ? activeAngle : 0.0f, colT1);

			DrawShadowText(tmFont, dInfo.str_time_left[0], tmRect0, Resize(0, 0, 0, 0), colT0, 0x00000000, false, true, 0);
			DrawShadowText(tmFont, dInfo.str_time_left[1], tmRect1, Resize(0, 0, 0, 0), colT1, 0x00000000, false, true, 0);
		}

		// Turn Badge: "回合" header + large white turn number + colored directional arrow
		DrawShadowText(guiFont ? guiFont : textFont, L"回合", Resize(628, 7, 692, 22), Resize(0, 0, 0, 0), 0xff94a3b8, 0x00000000, true, true, 0);
		DrawShadowText(lpBigFont, dataManager.GetNumString(dInfo.turn), Resize(638, 20, 682, 54), Resize(0, 0, 0, 0), 0xfff8fafc, 0x00000000, true, true, 0);
		{
			int cy = (int)(37.0f * yScale);
			int ah = std::max(5, (int)(6.5f * yScale));
			int aw = std::max(4, (int)(5.5f * xScale));
			int th = std::max(2, (int)(2.2f * yScale));
			irr::video::SColor arrowCol = isP0Turn ? kSelfCyan : kOppRose;
			if(isP0Turn) {
				int ax = (int)(631.0f * xScale);
				for(int dy = -ah; dy <= ah; ++dy) {
					int dx = (std::abs(dy) * aw) / ah;
					driver->draw2DRectangle(arrowCol, irr::core::recti(ax + dx, cy + dy, ax + dx + th, cy + dy + 1));
				}
			} else {
				int ax = (int)(689.0f * xScale);
				for(int dy = -ah; dy <= ah; ++dy) {
					int dx = (std::abs(dy) * aw) / ah;
					driver->draw2DRectangle(arrowCol, irr::core::recti(ax - dx - th, cy + dy, ax - dx, cy + dy + 1));
				}
			}
		}
	} else {
		if(isP0Turn) {
			driver->draw2DRectangle(0xa0000000, Resize(327, 8, 630, 51));
			driver->draw2DRectangleOutline(Resize(327, 8, 630, 51), 0xffff8080);
		} else {
			driver->draw2DRectangle(0xa0000000, Resize(689, 8, 992, 51));
			driver->draw2DRectangleOutline(Resize(689, 8, 992, 51), 0xffff8080);
		}
		if(dInfo.start_lp > 0) {
			constexpr float maxBarWidth = 292.0f;
			auto maxLP = dInfo.isTag ? std::max(dInfo.start_lp / 2, 1) : dInfo.start_lp;
			if(dInfo.lp[0] > maxLP) {
				auto layerCount = dInfo.lp[0] / maxLP;
				auto partialLP = dInfo.lp[0] % maxLP;
				auto bgColorPos = (layerCount - 1) % 5;
				auto fgColorPos = layerCount % 5;
				int barWidth = maxBarWidth * partialLP / maxLP;
				driver->draw2DImage(imageManager.tLPBar, Resize(333 + barWidth, 12, 625, 28), irr::core::recti(0, bgColorPos * 16, 16, (bgColorPos + 1) * 16), 0, 0, true);
				if(partialLP > 0) {
					driver->draw2DImage(imageManager.tLPBar, Resize(333, 12, 333 + barWidth, 28), irr::core::recti(0, fgColorPos * 16, 16, (fgColorPos + 1) * 16), 0, 0, true);
				}
			} else {
				int barWidth = maxBarWidth * dInfo.lp[0] / maxLP;
				driver->draw2DImage(imageManager.tLPBar, Resize(333, 12, 333 + barWidth, 28), irr::core::recti(0, 0, 16, 16), 0, 0, true);
			}
			if(dInfo.lp[1] > maxLP) {
				auto layerCount = dInfo.lp[1] / maxLP;
				auto partialLP = dInfo.lp[1] % maxLP;
				auto bgColorPos = (layerCount - 1) % 5;
				auto fgColorPos = layerCount % 5;
				int barWidth = maxBarWidth * partialLP / maxLP;
				driver->draw2DImage(imageManager.tLPBar, Resize(695, 12, 987 - barWidth, 28), irr::core::recti(0, bgColorPos * 16, 16, (bgColorPos + 1) * 16), 0, 0, true);
				if(partialLP > 0) {
					driver->draw2DImage(imageManager.tLPBar, Resize(987 - barWidth, 12, 987, 28), irr::core::recti(0, fgColorPos * 16, 16, (fgColorPos + 1) * 16), 0, 0, true);
				}
			} else {
				int barWidth = maxBarWidth * dInfo.lp[1] / maxLP;
				driver->draw2DImage(imageManager.tLPBar, Resize(987 - barWidth, 12, 987, 28), irr::core::recti(0, 0, 16, 16), 0, 0, true);
			}
		}
		auto tLPFrameRect = irr::core::recti(0, 0, imageManager.tLPFrame->getOriginalSize().Width, imageManager.tLPFrame->getOriginalSize().Height);
		driver->draw2DImage(imageManager.tLPFrame, Resize(329, 10, 629, 30), tLPFrameRect, 0, 0, true);
		driver->draw2DImage(imageManager.tLPFrame, Resize(691, 10, 991, 30), tLPFrameRect, 0, 0, true);
		if(!dInfo.isReplay && dInfo.player_type < 7 && dInfo.time_limit) {
			if(imageManager.tClock) {
				driver->draw2DImage(imageManager.tClock, ResizeCardMid(577, 32, 595, 50, 595, 41), irr::core::recti(0, 0, 128, 128), 0, 0, true);
				driver->draw2DImage(imageManager.tClock, ResizeCardMid(695, 32, 713, 50, 713, 41), irr::core::recti(0, 0, 128, 128), 0, 0, true);
			}
			DrawShadowText(numFont, dInfo.str_time_left[0], Resize(595, 31, 625, 50), Resize(0, 1, 2, 0), dInfo.time_color[0], 0xff000000, true, false, 0);
			DrawShadowText(numFont, dInfo.str_time_left[1], Resize(713, 31, 743, 50), Resize(0, 1, 2, 0), dInfo.time_color[1], 0xff000000, true, false, 0);

			driver->draw2DImage(imageManager.tCover[0], ResizeCardMid(538, 32, 550, 50, 550, 41), Resize(0, 0, CARD_IMG_WIDTH, CARD_IMG_HEIGHT), 0, 0, true);
			driver->draw2DImage(imageManager.tCover[1], ResizeCardMid(745, 32, 757, 50, 757, 41), Resize(0, 0, CARD_IMG_WIDTH, CARD_IMG_HEIGHT), 0, 0, true);

			DrawShadowText(numFont, dInfo.str_card_count[0], Resize(550, 31, 575, 50), Resize(0, 1, 2, 0), dInfo.card_count_color[0], 0xff000000, true, false, 0);
			DrawShadowText(numFont, dInfo.str_card_count[1], Resize(757, 31, 782, 50), Resize(0, 1, 2, 0), dInfo.card_count_color[1], 0xff000000, true, false, 0);

			DrawShadowText(numFont, dInfo.str_total_attack[0], Resize(486, 31, 536, 50), Resize(0, 1, 2, 0), dInfo.total_attack_color[0], 0xff000000, true, false, 0);
			DrawShadowText(numFont, dInfo.str_total_attack[1], Resize(793, 31, 843, 50), Resize(0, 1, 2, 0), dInfo.total_attack_color[1], 0xff000000, true, false, 0);

			driver->draw2DImage(imageManager.tAttack, ResizeCardMid(477, 32, 486, 50, 486, 41), irr::core::recti(32, 0, 96, 128), 0, 0, true);
			driver->draw2DImage(imageManager.tAttack, ResizeCardMid(784, 32, 793, 50, 793, 41), irr::core::recti(32, 0, 96, 128), 0, 0, true);
		} else {
			driver->draw2DImage(imageManager.tCover[0], ResizeCardMid(588, 32, 600, 50, 600, 41), Resize(0, 0, CARD_IMG_WIDTH, CARD_IMG_HEIGHT), 0, 0, true);
			driver->draw2DImage(imageManager.tCover[1], ResizeCardMid(695, 32, 707, 50, 707, 41), Resize(0, 0, CARD_IMG_WIDTH, CARD_IMG_HEIGHT), 0, 0, true);

			DrawShadowText(numFont, dInfo.str_card_count[0], Resize(600, 31, 625, 50), Resize(0, 1, 2, 0), dInfo.card_count_color[0], 0xff000000, true, false, 0);
			DrawShadowText(numFont, dInfo.str_card_count[1], Resize(707, 31, 732, 50), Resize(0, 1, 2, 0), dInfo.card_count_color[1], 0xff000000, true, false, 0);

			DrawShadowText(numFont, dInfo.str_total_attack[0], Resize(536, 31, 586, 50), Resize(0, 1, 2, 0), dInfo.total_attack_color[0], 0xff000000, true, false, 0);
			DrawShadowText(numFont, dInfo.str_total_attack[1], Resize(743, 31, 793, 50), Resize(0, 1, 2, 0), dInfo.total_attack_color[1], 0xff000000, true, false, 0);

			driver->draw2DImage(imageManager.tAttack, ResizeCardMid(527, 32, 536, 50, 536, 41), irr::core::recti(32, 0, 96, 128), 0, 0, true);
			driver->draw2DImage(imageManager.tAttack, ResizeCardMid(734, 32, 743, 50, 743, 41), irr::core::recti(32, 0, 96, 128), 0, 0, true);
		}
		DrawShadowText(numFont, dInfo.strLP[0], Resize(330, 12, 631, 30), Resize(0, 1, 2, 0), 0xffffff00, 0xff000000, true, false, 0);
		DrawShadowText(numFont, dInfo.strLP[1], Resize(691, 12, 992, 30), Resize(0, 1, 2, 0), 0xffffff00, 0xff000000, true, false, 0);

		if(!gameConf.hide_player_name) {
			irr::core::recti p1size = Resize(334, 31, 624, 50);
			irr::core::recti p2size = Resize(986, 31, 986, 50);
			if(!dInfo.isTag || !dInfo.tag_player[0])
				textFont->drawUstring(dInfo.hostname, p1size, 0xffffffff, false, false, 0);
			else
				textFont->drawUstring(dInfo.hostname_tag, p1size, 0xffffffff, false, false, 0);
			if(!dInfo.isTag || !dInfo.tag_player[1]) {
				auto cld = textFont->getDimension(dInfo.clientname);
				p2size.UpperLeftCorner.X -= cld.Width;
				textFont->drawUstring(dInfo.clientname, p2size, 0xffffffff, false, false, 0);
			} else {
				auto cld = textFont->getDimension(dInfo.clientname_tag);
				p2size.UpperLeftCorner.X -= cld.Width;
				textFont->drawUstring(dInfo.clientname_tag, p2size, 0xffffffff, false, false, 0);
			}
		}
		driver->draw2DRectangle(Resize(632, 10, 688, 30), 0x00000000, 0x00000000, 0xffffffff, 0xffffffff);
		driver->draw2DRectangle(Resize(632, 30, 688, 50), 0xffffffff, 0xffffffff, 0x00000000, 0x00000000);
		DrawShadowText(lpcFont, dataManager.GetNumString(dInfo.turn), Resize(635, 5, 687, 40), Resize(0, 0, 2, 0), 0x8000ffff, 0x80000000, true, false, 0);
	}
	if(lpframe) {
		dInfo.lp[lpplayer] -= lpd;
		myswprintf(dInfo.strLP[lpplayer], L"%d", dInfo.lp[lpplayer]);
		lpccolor -= 0x19000000;
		lpframe--;
	}
	if(lpcstring.size()) {
		if(gameConf.modern_ui) {
			++lpc_anim_frame;
			auto* fnt = lpcFont ? lpcFont : numFont;
			auto dim = fnt->getDimension(lpcstring.c_str());

			// 默认落点：对应玩家半场中线（效果伤害 / 支付 / 回复）
			irr::s32 cx = static_cast<irr::s32>(660.0f * xScale);
			irr::s32 cy = static_cast<irr::s32>((lpplayer == 0 ? 458.0f : 168.0f) * yScale);

			// 战斗伤害（落点 B）：投影受击或反伤怪兽 3D 坐标，适度上移避开角标与攻守气泡
			if(lpc_has_world_pos && smgr && camera) {
				auto sp = smgr->getSceneCollisionManager()->getScreenCoordinatesFrom3DPosition(
					lpc_world_pos + irr::core::vector3df(0.0f, 0.0f, 0.45f), camera);
				irr::s32 liftPx = lpc_is_direct
					? static_cast<irr::s32>((lpplayer == 0 ? 24.0f : -34.0f) * yScale)
					: static_cast<irr::s32>(46.0f * yScale);
				irr::s32 minX = static_cast<irr::s32>(360.0f * xScale);
				irr::s32 maxX = static_cast<irr::s32>(955.0f * xScale);
				irr::s32 minY = static_cast<irr::s32>(94.0f * yScale);
				irr::s32 maxY = static_cast<irr::s32>(530.0f * yScale);
				cx = std::max(minX, std::min(maxX, sp.X));
				cy = std::max(minY, std::min(maxY, sp.Y - liftPx));
			}

			// 弹性砸落 + 后半段延迟淡出上浮
			irr::u32 baseA = (lpccolor >> 24) & 0xff;
			irr::u32 cR = (lpccolor >> 16) & 0xff;
			irr::u32 cG = (lpccolor >> 8) & 0xff;
			irr::u32 cB = lpccolor & 0xff;

			irr::s32 yOff = 0;
			float alphaIn = 1.0f;
			if(lpc_anim_frame <= 4) {
				float t = static_cast<float>(lpc_anim_frame) / 4.0f;
				float drop = (1.0f - t) * (1.0f - t);
				float bounce = (lpc_anim_frame == 3) ? (lpc_heavy ? 4.5f : 3.0f) : 0.0f;
				yOff = static_cast<irr::s32>((-16.0f * drop + bounce) * yScale);
				alphaIn = 0.55f + 0.45f * std::min(1.0f, t * 1.35f);
			}
			float rollP = std::max(0.0f, std::min(1.0f, (255.0f - static_cast<float>(baseA)) / 250.0f));
			if(rollP > 0.001f) {
				yOff -= static_cast<irr::s32>(14.0f * rollP * yScale);
			}
			float fadeOut = (baseA >= 130)
				? 1.0f
				: std::max(0.0f, (static_cast<float>(baseA) - 5.0f) / 125.0f);
			float finalAlpha = std::max(0.0f, std::min(1.0f, alphaIn * fadeOut));
			irr::u32 aMain = static_cast<irr::u32>(finalAlpha * 255.0f + 0.5f);

			if(aMain > 2) {
				irr::s32 w = static_cast<irr::s32>(dim.Width);
				irr::s32 h = static_cast<irr::s32>(dim.Height);
				irr::s32 x0 = cx - w / 2;
				irr::s32 y0 = cy - h / 2 + yOff;
				irr::core::recti rc(x0, y0, x0 + w + 8, y0 + h + 8);

				// 方案 A：极细单层正下方贴边影 + 无描边单遍净字（零背景污渍）
				irr::s32 shY = std::max<irr::s32>(1, static_cast<irr::s32>(1.6f * yScale + 0.5f));
				fnt->drawUstring(lpcstring, rc + irr::core::position2di(0, shY),
					irr::video::SColor(static_cast<irr::u32>(finalAlpha * 180.0f), 4, 8, 16), false, false, 0);
				fnt->drawUstring(lpcstring, rc, irr::video::SColor(aMain, cR, cG, cB), false, false, 0);
			}
		} else {
			if(lpplayer == 0) {
				DrawShadowText(lpcFont, lpcstring, Resize(400, 472, 922, 520), Resize(0, 2, 2, 0), lpccolor, lpccolor | 0x00ffffff, true, false, 0);
			} else {
				DrawShadowText(lpcFont, lpcstring, Resize(400, 162, 922, 210), Resize(0, 2, 2, 0), lpccolor, lpccolor | 0x00ffffff, true, false, 0);
			}
		}
	}
	auto ProjectToVirtual = [&](const irr::core::vector3df& pos) -> irr::core::vector2di {
		irr::core::matrix4 trans = driver->getTransform(irr::video::ETS_PROJECTION);
		trans *= driver->getTransform(irr::video::ETS_VIEW);
		irr::f32 v[4] = { pos.X, pos.Y, pos.Z, 1.0f };
		trans.multiplyWith1x4Matrix(v);
		if(v[3] == 0.0f)
			return irr::core::vector2di(-1000, -1000);
		irr::f32 invW = 1.0f / v[3];
		irr::f32 vx = (v[0] * invW * 0.5f + 0.5f) * 1024.0f;
		irr::f32 vy = (0.5f - v[1] * invW * 0.5f) * 640.0f;
		return irr::core::vector2di((int)(vx + 0.5f), (int)(vy + 0.5f));
	};
	auto DrawZoneText = [&](const irr::video::S3DVertex* zone, float zHeight, const std::wstring& text, int yOffset = 0) {
		if(text.empty())
			return;
		float cx = (zone[0].Pos.X + zone[1].Pos.X) * 0.5f;
		float cy = (zone[0].Pos.Y + zone[2].Pos.Y) * 0.5f;
		auto pt = ProjectToVirtual(irr::core::vector3df(cx, cy, zHeight));
		pt.Y += yOffset;
		irr::core::recti center = Resize(pt.X, pt.Y, pt.X, pt.Y);
		irr::s32 sx = center.UpperLeftCorner.X;
		irr::s32 sy = center.UpperLeftCorner.Y;

		auto dim = numFont->getDimension(text.c_str());
		irr::s32 padX = std::max<irr::s32>(7, static_cast<irr::s32>(dim.Height * 0.34f));
		irr::s32 padY = std::max<irr::s32>(2, static_cast<irr::s32>(dim.Height * 0.10f));
		irr::s32 boxH = static_cast<irr::s32>(dim.Height) + padY * 2;
		irr::s32 boxW = std::max<irr::s32>(boxH + 4, static_cast<irr::s32>(dim.Width) + padX * 2);
		irr::s32 rad = std::max<irr::s32>(5, boxH / 3);
		irr::core::recti box(sx - boxW / 2, sy - boxH / 2, sx + boxW / 2, sy + boxH / 2);
		irr::core::recti shadow(box.UpperLeftCorner.X - 1, box.UpperLeftCorner.Y + 2, box.LowerRightCorner.X + 1, box.LowerRightCorner.Y + 3);

		DrawGlassPill(driver, shadow, rad + 1, irr::video::SColor(75, 0, 0, 0), irr::video::SColor(75, 0, 0, 0), irr::video::SColor(0, 0, 0, 0), false);
		DrawGlassPill(driver, box, rad, irr::video::SColor(162, 22, 30, 46), irr::video::SColor(180, 12, 17, 29), irr::video::SColor(150, 148, 163, 184), true);
		DrawShadowText(numFont, text, box, Resize(1, 1, 1, 1), 0xfffef08a, 0xff000000, true, true, 0);
	};
	auto DrawScaleText = [&](const irr::video::S3DVertex* zone, const wchar_t* text, bool isRight) {
		if(!text || !text[0])
			return;
		float cx = (zone[0].Pos.X + zone[1].Pos.X) * 0.5f;
		float cy = (zone[0].Pos.Y + zone[2].Pos.Y) * 0.5f;
		auto pt = ProjectToVirtual(irr::core::vector3df(cx, cy, 0.05f));
		pt.Y += (pt.Y > 320) ? 14 : -12;
		irr::core::recti center = Resize(pt.X, pt.Y, pt.X, pt.Y);
		irr::s32 sx = center.UpperLeftCorner.X;
		irr::s32 sy = center.UpperLeftCorner.Y;

		auto dim = numFont->getDimension(text);
		irr::s32 padY = std::max<irr::s32>(2, static_cast<irr::s32>(dim.Height * 0.12f));
		irr::s32 boxH = static_cast<irr::s32>(dim.Height) + padY * 2;
		irr::s32 barW = std::max<irr::s32>(3, boxH / 9);
		irr::s32 padX = std::max<irr::s32>(8, static_cast<irr::s32>(dim.Height * 0.38f));
		irr::s32 boxW = std::max<irr::s32>(static_cast<irr::s32>(boxH * 1.42f), static_cast<irr::s32>(dim.Width) + padX * 2 + barW + 4);
		irr::s32 rad = std::max<irr::s32>(5, boxH / 3);
		irr::core::recti box(sx - boxW / 2, sy - boxH / 2, sx + boxW / 2, sy + boxH / 2);

		irr::video::SColor accentCol = isRight ? irr::video::SColor(235, 251, 90, 104) : irr::video::SColor(235, 56, 189, 248);
		irr::video::SColor borderCol = isRight ? irr::video::SColor(185, 251, 90, 104) : irr::video::SColor(185, 56, 189, 248);
		irr::video::SColor glassTop  = isRight ? irr::video::SColor(168, 50, 22, 32) : irr::video::SColor(168, 22, 42, 68);
		irr::video::SColor glassBot  = irr::video::SColor(182, 12, 18, 32);

		irr::core::recti shadow(box.UpperLeftCorner.X - 1, box.UpperLeftCorner.Y + 2, box.LowerRightCorner.X + 1, box.LowerRightCorner.Y + 3);
		DrawGlassPill(driver, shadow, rad + 1, irr::video::SColor(75, 0, 0, 0), irr::video::SColor(75, 0, 0, 0), irr::video::SColor(0, 0, 0, 0), false);
		DrawGlassPill(driver, box, rad, glassTop, glassBot, borderCol, true);

		irr::s32 barPadV = std::max<irr::s32>(4, boxH / 4);
		irr::s32 barMargin = std::max<irr::s32>(4, barW + 1);
		irr::s32 barX = isRight ? (box.LowerRightCorner.X - barMargin - barW) : (box.UpperLeftCorner.X + barMargin);
		irr::core::recti barRect(barX, box.UpperLeftCorner.Y + barPadV, barX + barW, box.LowerRightCorner.Y - barPadV);
		DrawGlassPill(driver, barRect, barW / 2, accentCol, accentCol, accentCol, false);

		irr::s32 textShift = (barW + 2) / 2;
		irr::core::recti textRect(
			box.UpperLeftCorner.X + (isRight ? 0 : textShift),
			box.UpperLeftCorner.Y,
			box.LowerRightCorner.X - (isRight ? textShift : 0),
			box.LowerRightCorner.Y);
		irr::u32 textCol = isRight ? 0xffffe0e5 : 0xffe0f2fe;
		DrawShadowText(numFont, text, textRect, Resize(1, 1, 1, 1), textCol, 0xff000000, true, true, 0);
	};

	ClientCard* pcard;
	for(int i = 0; i < 7; ++i) {
		pcard = dField.mzone[0][i];
		if(pcard && pcard->code != 0) {
			auto& zone = matManager.vFieldMzone[0][i];
			float cx = (zone[0].Pos.X + zone[1].Pos.X) * 0.5f;
			float minX = std::min(zone[0].Pos.X, zone[1].Pos.X);
			float minY = std::min(zone[0].Pos.Y, zone[2].Pos.Y);
			float maxY = std::max(zone[0].Pos.Y, zone[2].Pos.Y);
			auto ptAD = ProjectToVirtual(irr::core::vector3df(cx, maxY, 0.05f));
			auto ptLV = ProjectToVirtual(irr::core::vector3df(minX, minY, 0.05f));
			DrawStatus(pcard, ptAD.X, ptAD.Y, ptLV.X + 2, ptLV.Y);
		}
	}
	static constexpr int oppOrder[7] = { 4, 3, 2, 1, 0, 6, 5 };
	for(int i : oppOrder) {
		pcard = dField.mzone[1][i];
		if(pcard && (pcard->position & POS_FACEUP)) {
			auto& zone = matManager.vFieldMzone[1][i];
			float cx = (zone[0].Pos.X + zone[1].Pos.X) * 0.5f;
			float minX = std::min(zone[0].Pos.X, zone[1].Pos.X);
			float minY = std::min(zone[0].Pos.Y, zone[2].Pos.Y);
			float maxY = std::max(zone[0].Pos.Y, zone[2].Pos.Y);
			auto ptAD = ProjectToVirtual(irr::core::vector3df(cx, minY, 0.05f));
			auto ptLV = ProjectToVirtual(irr::core::vector3df(minX, maxY, 0.05f));
			DrawStatus(pcard, ptAD.X, ptAD.Y, ptLV.X + 2, ptLV.Y);
		}
	}
	if(dInfo.duel_rule < 4) {
		pcard = dField.szone[0][6];
		if(pcard)
			DrawScaleText(matManager.vFieldSzone[0][6][rule], pcard->lscstring, false);
		pcard = dField.szone[0][7];
		if(pcard)
			DrawScaleText(matManager.vFieldSzone[0][7][rule], pcard->rscstring, true);
		pcard = dField.szone[1][6];
		if(pcard)
			DrawScaleText(matManager.vFieldSzone[1][6][rule], pcard->lscstring, false);
		pcard = dField.szone[1][7];
		if(pcard)
			DrawScaleText(matManager.vFieldSzone[1][7][rule], pcard->rscstring, true);
	} else {
		pcard = dField.szone[0][0];
		if(pcard && (pcard->type & TYPE_PENDULUM) && !pcard->equipTarget)
			DrawScaleText(matManager.vFieldSzone[0][0][rule], pcard->lscstring, false);
		pcard = dField.szone[0][4];
		if(pcard && (pcard->type & TYPE_PENDULUM) && !pcard->equipTarget)
			DrawScaleText(matManager.vFieldSzone[0][4][rule], pcard->rscstring, true);
		pcard = dField.szone[1][0];
		if(pcard && (pcard->type & TYPE_PENDULUM) && !pcard->equipTarget)
			DrawScaleText(matManager.vFieldSzone[1][0][rule], pcard->lscstring, false);
		pcard = dField.szone[1][4];
		if(pcard && (pcard->type & TYPE_PENDULUM) && !pcard->equipTarget)
			DrawScaleText(matManager.vFieldSzone[1][4][rule], pcard->rscstring, true);
	}
	static int chainHold[2][4] = {};
	static constexpr int pileLocs[4] = { LOCATION_EXTRA, LOCATION_DECK, LOCATION_GRAVE, LOCATION_REMOVED };
	auto hasRawChainAt = [&](int player, int loc) -> bool {
		if(!(dField.chains.size() > 1 || gameConf.draw_single_chain))
			return false;
		for(size_t i = 0; i < dField.chains.size(); ++i) {
			if(dField.chains[i].solved)
				break;
			if(dField.chains[i].controler == player && dField.chains[i].location == loc)
				return true;
		}
		return false;
	};
	for(int p = 0; p < 2; ++p) {
		for(int z = 0; z < 4; ++z) {
			if(hasRawChainAt(p, pileLocs[z])) {
				chainHold[p][z] = 20;
			} else if(dField.chains.empty()) {
				chainHold[p][z] = 0;
			} else if(chainHold[p][z] > 0) {
				--chainHold[p][z];
			}
		}
	}
	for(int p = 0; p < 2; ++p) {
		const int chainShift = (p == 0) ? 26 : -24;
		if(dField.extra[p].size()) {
			wchar_t extraStr[32];
			myswprintf(extraStr, L"%d (%d)", (int)dField.extra[p].size(), dField.extra_p_count[p]);
			DrawZoneText(matManager.vFieldExtra[p], dField.extra[p].size() * 0.01f + 0.03f, extraStr, chainHold[p][0] > 0 ? chainShift : 0);
		}
		if(dField.deck[p].size()) {
			DrawZoneText(matManager.vFieldDeck[p], dField.deck[p].size() * 0.01f + 0.03f, dataManager.GetNumString(dField.deck[p].size()), chainHold[p][1] > 0 ? chainShift : 0);
		}
		if(dField.grave[p].size()) {
			DrawZoneText(matManager.vFieldGrave[p][rule], dField.grave[p].size() * 0.01f + 0.03f, dataManager.GetNumString(dField.grave[p].size()), chainHold[p][2] > 0 ? chainShift : 0);
		}
		if(dField.remove[p].size()) {
			DrawZoneText(matManager.vFieldRemove[p][rule], dField.remove[p].size() * 0.01f + 0.03f, dataManager.GetNumString(dField.remove[p].size()), chainHold[p][3] > 0 ? chainShift : 0);
		}
	}
}
void Game::DrawStatus(ClientCard* pcard, int x1, int y1, int x2, int y2) {
	irr::s32 fontH = static_cast<irr::s32>(adFont->getDimension(L"0").Height);
	if(fontH <= 0)
		fontH = 12;
	bool isBottom = (y1 > y2);

	// 1. 卡片底边内侧：攻守 / Link 细长毛玻璃胶囊（紧贴卡边，不侵占邻格）
	const wchar_t* rightStr = (pcard->type & TYPE_LINK) ? pcard->linkstring : pcard->defstring;
	if(pcard->atkstring[0] && rightStr[0]) {
		irr::s32 atkW = static_cast<irr::s32>(adFont->getDimension(pcard->atkstring).Width);
		irr::s32 slashW = static_cast<irr::s32>(adFont->getDimension(L"/").Width);
		irr::s32 rightW = static_cast<irr::s32>(adFont->getDimension(rightStr).Width);
		irr::s32 gap = std::max<irr::s32>(2, fontH / 6);
		irr::s32 padX = std::max<irr::s32>(6, fontH / 3);
		irr::s32 padY = std::max<irr::s32>(1, fontH / 9);
		irr::s32 pillW = atkW + gap + slashW + gap + rightW + padX * 2;
		irr::s32 pillH = fontH + padY * 2;
		irr::s32 rad = std::max<irr::s32>(4, pillH / 3);

		irr::core::recti adAnchor = Resize(x1, y1, x1, y1);
		irr::s32 px = adAnchor.UpperLeftCorner.X - pillW / 2;
		irr::s32 py = isBottom ? (adAnchor.UpperLeftCorner.Y - pillH - 2) : (adAnchor.UpperLeftCorner.Y + 2);
		irr::core::recti adBox(px, py, px + pillW, py + pillH);
		irr::core::recti adShadow(adBox.UpperLeftCorner.X, adBox.UpperLeftCorner.Y + 1, adBox.LowerRightCorner.X, adBox.LowerRightCorner.Y + 2);

		irr::video::SColor adTop = (pcard->type & TYPE_LINK)
			? irr::video::SColor(182, 18, 34, 54)
			: irr::video::SColor(182, 20, 28, 42);
		irr::video::SColor adBot(198, 11, 16, 28);
		irr::video::SColor adBd = (pcard->type & TYPE_LINK)
			? irr::video::SColor(168, 56, 189, 248)
			: irr::video::SColor(150, 115, 134, 160);

		DrawGlassPill(driver, adShadow, rad, irr::video::SColor(78, 0, 0, 0), irr::video::SColor(78, 0, 0, 0), irr::video::SColor(0, 0, 0, 0), false);
		DrawGlassPill(driver, adBox, rad, adTop, adBot, adBd, true);

		irr::s32 curX = adBox.UpperLeftCorner.X + padX;
		irr::u32 atkCol = pcard->attack > pcard->base_attack ? 0xff86efac
			: pcard->attack < pcard->base_attack ? 0xfffb5a68 : 0xfff8fafc;
		DrawShadowText(adFont, pcard->atkstring, irr::core::recti(curX - 1, adBox.UpperLeftCorner.Y, curX + atkW + 1, adBox.LowerRightCorner.Y),
			Resize(1, 1, 1, 1), atkCol, 0xff000000, true, true, 0);
		curX += atkW + gap;
		DrawShadowText(adFont, L"/", irr::core::recti(curX - 1, adBox.UpperLeftCorner.Y, curX + slashW + 1, adBox.LowerRightCorner.Y),
			Resize(1, 1, 1, 1), 0xff94a3b8, 0xff000000, true, true, 0);
		curX += slashW + gap;
		irr::u32 rightCol = (pcard->type & TYPE_LINK) ? 0xff7dd3fc
			: (pcard->defense > pcard->base_defense ? 0xff86efac
				: pcard->defense < pcard->base_defense ? 0xfffb5a68 : 0xfff8fafc);
		DrawShadowText(adFont, rightStr, irr::core::recti(curX - 1, adBox.UpperLeftCorner.Y, curX + rightW + 1, adBox.LowerRightCorner.Y),
			Resize(1, 1, 1, 1), rightCol, 0xff000000, true, true, 0);
	}

	// 2. 卡片角内侧：等级 / 阶级迷你胶囊
	if(!(pcard->type & TYPE_LINK) && pcard->lvstring[0]) {
		irr::s32 lvTextW = static_cast<irr::s32>(adFont->getDimension(pcard->lvstring).Width);
		irr::s32 lvPadX = std::max<irr::s32>(5, fontH / 4);
		irr::s32 lvPadY = std::max<irr::s32>(1, fontH / 10);
		irr::s32 lvH = fontH + lvPadY * 2;
		irr::s32 lvW = std::max<irr::s32>(lvH + 2, lvTextW + lvPadX * 2);
		irr::s32 lvRad = std::max<irr::s32>(4, lvH / 3);

		irr::core::recti lvAnchor = Resize(x2, y2, x2, y2);
		irr::s32 ly = isBottom ? (lvAnchor.UpperLeftCorner.Y + 2) : (lvAnchor.UpperLeftCorner.Y - lvH - 2);
		irr::core::recti lvBox(lvAnchor.UpperLeftCorner.X, ly,
			lvAnchor.UpperLeftCorner.X + lvW, ly + lvH);
		irr::core::recti lvShadow(lvBox.UpperLeftCorner.X, lvBox.UpperLeftCorner.Y + 1, lvBox.LowerRightCorner.X, lvBox.LowerRightCorner.Y + 2);

		bool isXyz = (pcard->type & TYPE_XYZ) != 0;
		bool isTuner = (pcard->type & TYPE_TUNER) != 0;
		irr::video::SColor lvTop = isXyz ? irr::video::SColor(180, 42, 24, 58)
			: isTuner ? irr::video::SColor(180, 18, 46, 34) : irr::video::SColor(178, 22, 31, 46);
		irr::video::SColor lvBot(196, 11, 16, 28);
		irr::video::SColor lvBd = isXyz ? irr::video::SColor(178, 192, 132, 252)
			: isTuner ? irr::video::SColor(178, 74, 222, 128) : irr::video::SColor(150, 120, 140, 168);
		irr::u32 lvCol = isXyz ? 0xfff0abfc : isTuner ? 0xff86efac : 0xfff8fafc;

		DrawGlassPill(driver, lvShadow, lvRad, irr::video::SColor(78, 0, 0, 0), irr::video::SColor(78, 0, 0, 0), irr::video::SColor(0, 0, 0, 0), false);
		DrawGlassPill(driver, lvBox, lvRad, lvTop, lvBot, lvBd, true);
		DrawShadowText(adFont, pcard->lvstring, lvBox, Resize(1, 1, 1, 1), lvCol, 0xff000000, true, true, 0);
	}
}
void Game::DrawGUI() {
	while(btnImagePending.size()) {
		auto mit = btnImagePending.cbegin();
		auto button = mit->first;
		int code = mit->second.first;
		bool rotated = mit->second.second;
		button->setImage(imageManager.GetTextureButton(code, rotated));
		btnCardImgInfo[button] = {code, rotated};
		btnFacedownImgInfo.erase(button);
		btnImagePending.erase(mit);
	}
	for(auto fit = fadingList.begin(); fit != fadingList.end();) {
		auto fthis = fit++;
		FadingUnit& fu = *fthis;
		if(fu.fadingFrame) {
			fu.guiFading->setVisible(true);
			if(fu.isFadein) {
				if(fu.fadingFrame > 5) {
					fu.fadingUL.X -= fu.fadingDiff.X;
					fu.fadingLR.X += fu.fadingDiff.X;
					fu.fadingFrame--;
					fu.guiFading->setRelativePosition(irr::core::recti(fu.fadingUL, fu.fadingLR));
				} else {
					fu.fadingUL.Y -= fu.fadingDiff.Y;
					fu.fadingLR.Y += fu.fadingDiff.Y;
					fu.fadingFrame--;
					if(!fu.fadingFrame) {
						fu.guiFading->setRelativePosition(fu.fadingSize);
						SetImageButtonDrawing(fu.guiFading, true);
						env->setFocus(fu.guiFading);
					} else
						fu.guiFading->setRelativePosition(irr::core::recti(fu.fadingUL, fu.fadingLR));
				}
			} else {
				if(fu.fadingFrame > 5) {
					fu.fadingUL.Y += fu.fadingDiff.Y;
					fu.fadingLR.Y -= fu.fadingDiff.Y;
					fu.fadingFrame--;
					fu.guiFading->setRelativePosition(irr::core::recti(fu.fadingUL, fu.fadingLR));
				} else {
					fu.fadingUL.X += fu.fadingDiff.X;
					fu.fadingLR.X -= fu.fadingDiff.X;
					fu.fadingFrame--;
					if(!fu.fadingFrame) {
						fu.guiFading->setVisible(false);
						fu.guiFading->setRelativePosition(fu.fadingSize);
						SetImageButtonDrawing(fu.guiFading, false);
					} else
						fu.guiFading->setRelativePosition(irr::core::recti(fu.fadingUL, fu.fadingLR));
				}
				if(fu.signalAction && !fu.fadingFrame) {
					DuelClient::SendResponse();
					fu.signalAction = false;
				}
			}
		} else if(fu.autoFadeoutFrame) {
			fu.autoFadeoutFrame--;
			if(!fu.autoFadeoutFrame)
				HideElement(fu.guiFading);
		} else
			fadingList.erase(fthis);
	}
	if(!dInfo.isStarted || is_building) {
		ResetZoneSummary();
	} else {
		UpdateDuelCardInfoDock(true);
		if(!(wBigCard && wBigCard->isVisible()))
			DrawDuelPanelsBack();
	}
	if(gameConf.modern_ui && !(wBigCard && wBigCard->isVisible()))
		DrawHintMsg();
	env->drawAll();
	if(dInfo.isStarted && !is_building && !(wBigCard && wBigCard->isVisible())) {
		DrawMiniControlAccents();
		DrawZoneSummary();
	}
	DrawCardTextSearchLinks();
	DrawCardInfoLockVisuals();
	if(!dInfo.isStarted || is_building) {
		if(setcode_drawer_open)
			CloseSetcodeDrawer();
		CloseZoneRevealDrawer();
	} else {
		SyncZoneDrawerMutex();
		if(!(wBigCard && wBigCard->isVisible())) {
			if(setcode_drawer_open)
				DrawSetcodeDrawer();
			else if(zone_reveal_drawer_open)
				DrawZoneRevealDrawer();
			DrawCardGrid();
		}
	}
	if(!is_building && !(wBigCard && wBigCard->isVisible()))
		DrawHandSelect();
}
void Game::DrawCardTextSearchLinks() {
	std::vector<CardTextSearchSegment> segments;
	CollectCardTextSearchSegments(segments);
	if(segments.empty())
		return;
	const irr::video::SColor link_color = gameConf.modern_ui
		? irr::video::SColor(255, 56, 189, 248)
		: irr::video::SColor(255, 0, 112, 255);
	const irr::core::recti clip = stText->getAbsolutePosition();
	for(const auto& segment : segments) {
		guiFont->drawUstring(segment.text, segment.rect, link_color, false, false, &clip);
		irr::core::recti line(
			std::max(segment.rect.UpperLeftCorner.X, clip.UpperLeftCorner.X),
			segment.rect.LowerRightCorner.Y - 2,
			std::min(segment.rect.LowerRightCorner.X, clip.LowerRightCorner.X),
			segment.rect.LowerRightCorner.Y);
		if(line.UpperLeftCorner.X < line.LowerRightCorner.X)
			driver->draw2DRectangle(link_color, line, &clip);
	}
}
void Game::DrawSpec() {
	irr::s32 midx = 574 + (CARD_IMG_WIDTH * 0.5);
	irr::s32 midy = 150 + (CARD_IMG_HEIGHT * 0.5);
	if(showcard) {
		switch(showcard) {
		case 1: {
			driver->draw2DImage(imageManager.GetTexture(showcardcode, true), ResizeCardHint(574, 150), true);
			driver->draw2DImage(imageManager.tMask, ResizeCardMid(574, 150, 574 + (showcarddif > CARD_IMG_WIDTH ? CARD_IMG_WIDTH : showcarddif), 150 + CARD_IMG_HEIGHT, midx, midy),
								irr::core::recti(CARD_IMG_HEIGHT - showcarddif, 0, CARD_IMG_HEIGHT - (showcarddif > CARD_IMG_WIDTH ? showcarddif - CARD_IMG_WIDTH : 0), CARD_IMG_HEIGHT), 0, 0, true);
			showcarddif += 15;
			if(showcarddif >= CARD_IMG_HEIGHT) {
				showcard = 2;
				showcarddif = 0;
			}
			break;
		}
		case 2: {
			driver->draw2DImage(imageManager.GetTexture(showcardcode, true), ResizeCardHint(574, 150), true);
			driver->draw2DImage(imageManager.tMask, ResizeCardMid(574 + showcarddif, 150, 574 + CARD_IMG_WIDTH, 150 + CARD_IMG_HEIGHT, midx, midy),
								irr::core::recti(0, 0, CARD_IMG_WIDTH - showcarddif, CARD_IMG_HEIGHT), 0, 0, true);
			showcarddif += 15;
			if(showcarddif >= CARD_IMG_WIDTH) {
				showcard = 0;
			}
			break;
		}
		case 3: {
			driver->draw2DImage(imageManager.GetTexture(showcardcode, true), ResizeCardHint(574, 150), true);
			if(imageManager.tNegated) {
				auto sz = imageManager.tNegated->getOriginalSize();
				driver->draw2DImage(imageManager.tNegated, ResizeCardMid(536 + showcarddif, 141 + showcarddif, 792 - showcarddif, 397 - showcarddif, midx, midy), irr::core::recti(0, 0, sz.Width, sz.Height), 0, 0, true);
			}
			if(showcarddif < 64)
				showcarddif += 4;
			break;
		}
		case 4: {
			irr::u32 acolor = ((irr::u32)showcarddif << 24) | 0xffffff;
			matManager.c2d[0] = acolor;
			matManager.c2d[1] = acolor;
			matManager.c2d[2] = acolor;
			matManager.c2d[3] = acolor;
			driver->draw2DImage(imageManager.GetTexture(showcardcode, true), ResizeCardHint(574, 150, 574 + CARD_IMG_WIDTH, 150 + CARD_IMG_HEIGHT),
								ResizeFit(0, 0, CARD_IMG_WIDTH, CARD_IMG_HEIGHT), 0, matManager.c2d, true);
			if(showcarddif < 255)
				showcarddif += 17;
			break;
		}
		case 5: {
			irr::u32 acolor = ((irr::u32)showcarddif << 25) | 0xffffff;
			matManager.c2d[0] = acolor;
			matManager.c2d[1] = acolor;
			matManager.c2d[2] = acolor;
			matManager.c2d[3] = acolor;
			driver->draw2DImage(imageManager.GetTexture(showcardcode, true), ResizeCardMid(662 - showcarddif * 0.69685f, 277 - showcarddif, 662 + showcarddif * 0.69685f, 277 + showcarddif, midx, midy),
								ResizeFit(0, 0, CARD_IMG_WIDTH, CARD_IMG_HEIGHT), 0, matManager.c2d, true);
			if(showcarddif < 127)
				showcarddif += 9;
			break;
		}
		case 6: {
			driver->draw2DImage(imageManager.GetTexture(showcardcode, true), ResizeCardHint(574, 150), true);
			if(imageManager.tNumber) {
				auto sz = imageManager.tNumber->getOriginalSize();
				irr::s32 cw = static_cast<irr::s32>(sz.Width / 5);
				irr::s32 ch = static_cast<irr::s32>(sz.Height / 4);
				driver->draw2DImage(imageManager.tNumber, ResizeCardMid(536 + showcarddif, 141 + showcarddif, 792 - showcarddif, 397 - showcarddif, midx, midy),
				                    irr::core::recti((showcardp % 5) * cw, (showcardp / 5) * ch, (showcardp % 5 + 1) * cw, (showcardp / 5 + 1) * ch), 0, 0, true);
			}
			if(showcarddif < 64)
				showcarddif += 4;
			break;
		}
		case 7: {
			float mul = xScale;
			if(xScale > yScale)
				mul = yScale;
			irr::core::vector2d<irr::s32> corner[4];
			float y = sin(showcarddif * 3.1415926f / 180.0f) * CARD_IMG_HEIGHT * mul;
			irr::s32 winx = midx * xScale + (574 - midx) * mul;
			irr::s32 winx2 = midx * xScale + (751 - midx) * mul;
			irr::s32 winy = midy * yScale + (404 - midy) * mul;
			corner[0] = irr::core::vector2d<irr::s32>(winx - (CARD_IMG_HEIGHT * mul - y) * 0.3f, winy - y);
			corner[1] = irr::core::vector2d<irr::s32>(winx2 + (CARD_IMG_HEIGHT * mul - y) * 0.3f, winy - y);
			corner[2] = irr::core::vector2d<irr::s32>(winx, winy);
			corner[3] = irr::core::vector2d<irr::s32>(winx2, winy);
			Draw2DImageQuad(driver, imageManager.GetTexture(showcardcode, true), ResizeFit(0, 0, CARD_IMG_WIDTH, CARD_IMG_HEIGHT), corner);
			showcardp++;
			showcarddif += 9;
			if(showcarddif >= 90)
				showcarddif = 90;
			if(showcardp == 60) {
				showcardp = 0;
				showcarddif = 0;
			}
			break;
		}
		case 100: {
			if((wFTSelect && wFTSelect->isVisible()) || (wHand && wHand->isVisible())) {
				showcard = 0;
				break;
			}
			const int maxFrame = gameConf.quick_animation ? 52 : 60;
			if(showcardp < maxFrame) {
				const float uiScale = std::min(xScale, yScale);
				auto drawHandTex = [&](irr::video::ITexture* tex, irr::f32 cx, irr::f32 cy, bool isOpp) {
					if(!tex)
						return;
					const auto sz = tex->getOriginalSize();
					const irr::u32 maxDim = std::max(sz.Width, sz.Height);
					const bool isSquare = (maxDim > 0)
						&& (std::abs(static_cast<irr::s32>(sz.Width) - static_cast<irr::s32>(sz.Height)) <= static_cast<irr::s32>(maxDim) / 10);
					irr::s32 w = 0;
					irr::s32 h = 0;
					if(isSquare) {
						w = static_cast<irr::s32>(112.0f * uiScale + 0.5f);
						h = w;
					} else {
						h = static_cast<irr::s32>(128.0f * uiScale + 0.5f);
						w = (sz.Height > 0)
							? static_cast<irr::s32>(h * (static_cast<float>(sz.Width) / sz.Height) + 0.5f)
							: static_cast<irr::s32>(89.0f * uiScale + 0.5f);
					}
					const irr::s32 x = static_cast<irr::s32>(cx - w * 0.5f + 0.5f);
					const irr::s32 y = static_cast<irr::s32>(cy - h * 0.5f + 0.5f);
					const irr::core::recti dstRc(x, y, x + w, y + h);
					if(gameConf.modern_ui) {
						const irr::core::recti shRc(x - 3, y - 3, x + w + 3, y + h + 3);
						ZoneDrawRoundedFill(driver, shRc, 6, irr::video::SColor(135, 4, 8, 16));
					}
					driver->draw2DImage(tex, dstRc,
						irr::core::recti(0, 0, static_cast<irr::s32>(sz.Width), static_cast<irr::s32>(sz.Height)),
						nullptr, nullptr, true);
					if(gameConf.modern_ui) {
						const irr::video::SColor rimCol = isOpp
							? irr::video::SColor(225, 251, 90, 104)
							: irr::video::SColor(225, 56, 189, 248);
						const irr::core::recti rimOuter(x - 1, y - 1, x + w + 1, y + h + 1);
						ZoneDrawRoundedBorder(driver, rimOuter, 4, rimCol);
						ZoneDrawRoundedBorder(driver, dstRc, 3, rimCol);
					}
				};
				drawHandTex(imageManager.tHand[(showcardcode >> 16) & 0x3], (615.0f + 44.5f) * xScale, (showcarddif + 64.0f) * yScale, true);
				drawHandTex(imageManager.tHand[showcardcode & 0x3], (615.0f + 44.5f) * xScale, (540.0f - showcarddif + 64.0f) * yScale, false);
				const int stepCount = gameConf.quick_animation ? 2 : 1;
				for(int s = 0; s < stepCount && showcardp < maxFrame; ++s) {
					float dy = -0.333333f * showcardp + 10;
					showcardp++;
					if(showcardp < 30)
						showcarddif += (int)dy;
				}
			} else
				showcard = 0;
			break;
		}
		case 101: {
			const wchar_t* lstr = L"";
			switch(showcardcode) {
			case 1:
				lstr = L"You Win!";
				break;
			case 2:
				lstr = L"You Lose!";
				break;
			case 3:
				lstr = L"Draw Game";
				break;
			case 4:
				lstr = L"Draw Phase";
				break;
			case 5:
				lstr = L"Standby Phase";
				break;
			case 6:
				lstr = L"Main Phase 1";
				break;
			case 7:
				lstr = L"Battle Phase";
				break;
			case 8:
				lstr = L"Main Phase 2";
				break;
			case 9:
				lstr = L"End Phase";
				break;
			case 10:
				lstr = L"Next Players Turn";
				break;
			case 11:
				lstr = L"Duel Start";
				break;
			case 12:
				lstr = L"Duel1 Start";
				break;
			case 13:
				lstr = L"Duel2 Start";
				break;
			case 14:
				lstr = L"Duel3 Start";
				break;
			}
			auto pos = lpcFont->getDimension(lstr);
			if(showcardp < 10) {
				irr::u32 alpha = (irr::u32)(showcardp * 25) << 24;
				DrawShadowText(lpcFont, lstr, ResizePhaseHint(660 - (9 - showcardp) * 40, 290, 960, 370, pos.Width), Resize(-1, -1, 0, 0), alpha | 0xffffff, alpha);
			} else if(showcardp < showcarddif) {
				DrawShadowText(lpcFont, lstr, ResizePhaseHint(660, 290, 960, 370, pos.Width), Resize(-1, -1, 0, 0), 0xffffffff);
				if(dInfo.vic_string.size() && (showcardcode == 1 || showcardcode == 2)) {
					int w = guiFont->getDimension(dInfo.vic_string).Width;
					if(w < 200)
						w = 200;
					driver->draw2DRectangle(0xa0000000, ResizeWin(640 - w / 2, 320, 690 + w / 2, 340));
					DrawShadowText(guiFont, dInfo.vic_string, ResizeWin(640 - w / 2, 320, 690 + w / 2, 340), Resize(-2, -1, 0, 0), 0xffffffff, 0xff000000, true, true, 0);
				}
			} else if(showcardp < showcarddif + 10) {
				irr::u32 alpha = (irr::u32)((showcarddif + 10 - showcardp) * 25) << 24;
				DrawShadowText(lpcFont, lstr, ResizePhaseHint(660 + (showcardp - showcarddif) * 40, 290, 960, 370, pos.Width), Resize(-1, -1, 0, 0), alpha | 0xffffff, alpha);
			}
			showcardp++;
			break;
		}
		}
		if (auto_watch_mode && showcardcode > 9999 && (showcardcode & 0xFFFCFFFC) > 0) {
			mainGame->ShowCardInfo(showcardcode);
		}
	}
	if(!gameConf.modern_ui && is_attacking) {
		irr::core::matrix4 matk;
		matk.setTranslation(atk_t);
		matk.setRotationRadians(atk_r);
		driver->setTransform(irr::video::ETS_WORLD, matk);
		driver->setMaterial(matManager.mATK);
		driver->drawVertexPrimitiveList(&matManager.vArrow[attack_sv], 12, matManager.iArrow, 10, irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLE_STRIP);
		attack_sv += 4;
		if (attack_sv > 28)
			attack_sv = 0;
	}
	bool showChat = true;
	if(hideChat) {
	    showChat = false;
	    hideChatTimer = 10;
	} else if(hideChatTimer > 0) {
	    showChat = false;
	    hideChatTimer--;
	}
	int chatRectY = 0;
	for(int i = 0; i < 8; ++i) {
		static unsigned int chatColor[] = {0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xff8080ff, 0xffff4040, 0xffff4040,
		                                   0xffff4040, 0xff40ff40, 0xff4040ff, 0xff40ffff, 0xffff40ff, 0xffffff40, 0xffffffff, 0xff808080, 0xff404040};
		if(chatTiming[i]) {
			chatTiming[i]--;
			if(!is_building) {
				if(dInfo.isStarted && i >= 5)
					continue;
				if(!showChat && i > 2)
					continue;
			}

			int x = wChat->getRelativePosition().UpperLeftCorner.X;
			int y = wChat->getRelativePosition().UpperLeftCorner.Y - 2;
			int maxwidth = 705 * xScale;
			if(is_building) {
				x = 810 * xScale;
				maxwidth = 205 * xScale;
			}

			std::wstring msg = SetStaticText(nullptr, maxwidth, guiFont, chatMsg[i].c_str());
			int w = guiFont->getDimension(msg).Width;
			int h = guiFont->getDimension(msg).Height + 2;

			irr::core::recti rectloc(x, y - chatRectY - h, x + 2 + w, y - chatRectY);
			irr::core::recti msgloc(x, y - chatRectY - h, x - 4, y - chatRectY);
			irr::core::recti shadowloc = msgloc + irr::core::vector2di(1, 1);

			driver->draw2DRectangle(rectloc, 0xa0000000, 0xa0000000, 0xa0000000, 0xa0000000);
			guiFont->drawUstring(msg, msgloc, 0xff000000, false, false);
			guiFont->drawUstring(msg, shadowloc, chatColor[chatType[i]], false, false);

			chatRectY += h;
		}
	}
}
void Game::DrawBackImage(irr::video::ITexture* texture) {
	if(!texture)
		return;
	driver->draw2DImage(texture, Resize(0, 0, GAME_WINDOW_WIDTH, GAME_WINDOW_HEIGHT), irr::core::recti(0, 0, texture->getOriginalSize().Width, texture->getOriginalSize().Height));
}
void Game::ShowElement(irr::gui::IGUIElement * win, int autoframe) {
	FadingUnit fu;
	fu.fadingSize = win->getRelativePosition();
	for(auto fit = fadingList.begin(); fit != fadingList.end(); ++fit)
		if(win == fit->guiFading && win != wOptions && win != wANNumber && win != wCardSelect && win != wCardDisplay && win != wHand
			&& win != wQuery && win != wMessage && win != wSurrender && win != wACMessage) // the size of these windows is always set before showing
			fu.fadingSize = fit->fadingSize;
	irr::core::vector2di center = fu.fadingSize.getCenter();
	fu.fadingDiff.X = fu.fadingSize.getWidth() / 10;
	fu.fadingDiff.Y = (fu.fadingSize.getHeight() - 4) / 10;
	fu.fadingUL = center;
	fu.fadingLR = center;
	fu.fadingUL.Y -= 2;
	fu.fadingLR.Y += 2;
	fu.guiFading = win;
	fu.isFadein = true;
	fu.fadingFrame = 10;
	fu.autoFadeoutFrame = autoframe;
	fu.signalAction = 0;
	SetImageButtonDrawing(win, false);
	win->setRelativePosition(irr::core::recti(center.X, center.Y, 0, 0));
	win->setVisible(true);
	fadingList.push_back(fu);
}
void Game::HideElement(irr::gui::IGUIElement * win, bool set_action) {
	if(cardinfo_locked && cardinfo_autolock_win && cardinfo_autolock_win == win)
		UnlockCardInfo(false);
	if(!win->isVisible() && !set_action)
		return;
	FadingUnit fu;
	fu.fadingSize = win->getRelativePosition();
	for(auto fit = fadingList.begin(); fit != fadingList.end(); ++fit)
		if(win == fit->guiFading)
			fu.fadingSize = fit->fadingSize;
	fu.fadingDiff.X = fu.fadingSize.getWidth() / 10;
	fu.fadingDiff.Y = (fu.fadingSize.getHeight() - 4) / 10;
	fu.fadingUL = fu.fadingSize.UpperLeftCorner;
	fu.fadingLR = fu.fadingSize.LowerRightCorner;
	fu.guiFading = win;
	fu.isFadein = false;
	fu.fadingFrame = 10;
	fu.autoFadeoutFrame = 0;
	fu.signalAction = set_action;
	SetImageButtonDrawing(win, false);
	if(win == wCardSelect) {
		stCardListTip->setVisible(false);
		for(auto& pcard : dField.selectable_cards)
			dField.SetShowMark(pcard, false);
		ResetCardGridState(0, false);
	}
	if(win == wCardDisplay) {
		stCardListTip->setVisible(false);
		for(auto& pcard : dField.display_cards)
			dField.SetShowMark(pcard, false);
		ResetCardGridState(1, false);
	}
	fadingList.push_back(fu);
}
void Game::PopupElement(irr::gui::IGUIElement * element, int hideframe) {
	soundManager.PlayDialogSound(element);
	element->getParent()->bringToFront(element);
	if(element == wCardSelect)
		card_grid[0].openSeq = ++card_grid_seq;
	else if(element == wCardDisplay)
		card_grid[1].openSeq = ++card_grid_seq;
	else if(element == wHand) {
		hand_select_hover = -1;
		LayoutHandSelectWindow();
	} else if(element == wQuery || element == wSurrender || element == wMessage || element == wACMessage) {
		FitSystemPopupWindow(element);
	}
	if(!is_building)
		dField.panel = element;
	env->setFocus(element);
	if(!hideframe)
		ShowElement(element);
	else ShowElement(element, hideframe);
}
void Game::SetImageButtonDrawing(irr::gui::IGUIElement* element, bool draw) {
// YGOPro was hiding the image of buttons during fading (animation), but this feature is not meaningful, and the official CGUIButton don't support to setDrawImage.
#if false
	if(element == wPosSelect) {
		btnPSAU->setDrawImage(draw);
		btnPSAD->setDrawImage(draw);
		btnPSDU->setDrawImage(draw);
		btnPSDD->setDrawImage(draw);
	}
	if(element == wCardSelect) {
		for(int i = 0; i < 5; ++i)
			btnCardSelect[i]->setDrawImage(draw);
	}
	if(element == wCardDisplay) {
		for(int i = 0; i < 5; ++i)
			btnCardDisplay[i]->setDrawImage(draw);
	}
#endif
}
void Game::WaitFrameSignal(int frame) {
	frameSignal.Reset();
	signalFrame = (gameConf.quick_animation && frame >= 12) ? 12 : frame;
	frameSignal.Wait();
}
void Game::DrawThumb(const CardDataC* cp, irr::core::vector2di pos, float mul, const LFList* lflist) {
	if(!cp)
		return;
	auto code = cp->code;
	auto lcode = cp->get_duel_code();
	irr::video::ITexture* img = imageManager.GetTextureThumb(code);
	if(img == nullptr)
		return; //nullptr->getSize() will cause a crash
	int cw     = (int)(CARD_THUMB_WIDTH * mul);
	int ch     = (int)(CARD_THUMB_HEIGHT * mul);
	int lim_sz = (int)(20 * mul);
	irr::core::recti dragloc(pos.X, pos.Y, pos.X + cw, pos.Y + ch);
	irr::core::recti limitloc(pos.X, pos.Y, pos.X + lim_sz, pos.Y + lim_sz);
	irr::core::recti otloc(pos.X + (int)(7 * mul), pos.Y + (int)(50 * mul),
	                       pos.X + (int)(37 * mul), pos.Y + (int)(65 * mul));
	Draw2DImageFiltered(driver, img, dragloc, nullptr, true);
	auto current_limitloc = limitloc;
	auto credit_max_display = CARD_THUMB_WIDTH / 20;
	auto next_limitloc = [&]() {
		auto this_limitloc = current_limitloc;
		auto width = current_limitloc.getWidth();
		current_limitloc.UpperLeftCorner.X += width;
		current_limitloc.LowerRightCorner.X += width;
		--credit_max_display;
		return this_limitloc;
	};
	auto lfit = lflist->content.find(cp->get_original_code());
	if (lfit != lflist->content.end() && lfit->second >= 0 && lfit->second <= 2) {
		auto lim_texture_offset_x = 0;
		auto lim_texture_offset_y = 0;
		if(lfit->second == 1) {
			lim_texture_offset_x = 64;
		} else if(lfit->second == 2) {
			lim_texture_offset_y = 64;
		}
		driver->draw2DImage(imageManager.tLim, next_limitloc(), irr::core::recti(lim_texture_offset_x, lim_texture_offset_y, lim_texture_offset_x + 64, lim_texture_offset_y + 64), 0, 0, true);
	}
	auto lfcredit = lflist->credits.find(lcode);
	if(lfcredit != lflist->credits.end()) {
		for(auto& credit_entry : lfcredit->second) {
			if(credit_max_display <= 0)
				break;
			auto value = credit_entry.second;
			if(value > 0 && value <= 100) {
				auto cvalue = value - 1; // 1-100 => 0-99
				// pick the first and second digit
				auto digit1 = cvalue / 10;
				auto digit2 = cvalue % 10;
				auto credit_texture_offset_x = digit2 * 64;
				auto credit_texture_offset_y = digit1 * 64;
				driver->draw2DImage(imageManager.tLimCredit, next_limitloc(), irr::core::recti(credit_texture_offset_x, credit_texture_offset_y, credit_texture_offset_x + 64, credit_texture_offset_y + 64), 0, 0, true);
			}
		}
	}
	bool showAvail = false;
	bool showNotAvail = false;
	int filter_lm = cbLimit->getSelected();
	bool avail = !((filter_lm == 4 && !(cp->ot & AVAIL_OCG))
				|| (filter_lm == 5 && !(cp->ot & AVAIL_TCG))
				|| (filter_lm == 6 && !(cp->ot & AVAIL_SC))
				|| (filter_lm == 7 && !(cp->ot & AVAIL_CUSTOM))
				|| (filter_lm == 8 && !(cp->ot & AVAIL_OCG))
				|| (filter_lm == 9 && !(cp->ot & AVAIL_TCG))
				|| (filter_lm == 10 && (cp->ot & AVAIL_OCGTCG) != AVAIL_OCGTCG));
	if(filter_lm >= 4) {
		showAvail = avail;
		showNotAvail = !avail;
	} else if(!(cp->ot & gameConf.defaultOT)) {
		showNotAvail = true;
	}
	if(showAvail) {
		if((cp->ot & AVAIL_OCG) && !(cp->ot & AVAIL_TCG))
			driver->draw2DImage(imageManager.tOT, otloc, irr::core::recti(0, 128, 128, 192), 0, 0, true);
		else if((cp->ot & AVAIL_TCG) && !(cp->ot & AVAIL_OCG))
			driver->draw2DImage(imageManager.tOT, otloc, irr::core::recti(0, 192, 128, 256), 0, 0, true);
	} else if(showNotAvail) {
		if(cp->ot & AVAIL_OCG)
			driver->draw2DImage(imageManager.tOT, otloc, irr::core::recti(0, 0, 128, 64), 0, 0, true);
		else if(cp->ot & AVAIL_TCG)
			driver->draw2DImage(imageManager.tOT, otloc, irr::core::recti(0, 64, 128, 128), 0, 0, true);
		else if(!avail)
			driver->draw2DImage(imageManager.tLim, otloc, irr::core::recti(0, 0, 64, 64), 0, 0, true);
	}
}
void Game::DrawDeckBd() {
	wchar_t textBuffer[64];
	int mainsize = deckManager.current_deck.main.size();

	// ====== Scale setup ======
	float mul = xScale;
	if(xScale > yScale) mul = yScale;
	float cw     = CARD_THUMB_WIDTH  * mul;
	float ch     = CARD_THUMB_HEIGHT * mul;
	float dx_max = (436.0f / 9.0f) * mul;
	float dy     = 68.0f * mul;
	float panel_left  = 314.0f * xScale;
	float panel_right = 797.0f * xScale;
	float panel_w     = panel_right - panel_left;

	// ====== Vertical layout (bottom-up, mul-scaled panels, yScale-scaled headers/gaps) ======
	float hdr_h   = 20.0f * yScale;
	float sec_gap = 4.0f * yScale;
	float zone_h  = ch + 6.0f * mul;    // 1-row panel: 3*mul top pad + card + 3*mul bot pad
	float total_bot  = 630.0f * yScale;

	float sd_zone_bot = total_bot;
	float sd_zone_top = sd_zone_bot - zone_h;
	float sd_hdr_bot  = sd_zone_top - 3.0f * mul;
	float sd_hdr_top  = sd_hdr_bot - hdr_h;
	float ex_zone_bot = sd_hdr_top - sec_gap;
	float ex_zone_top = ex_zone_bot - zone_h;
	float ex_hdr_bot  = ex_zone_top - 3.0f * mul;
	float ex_hdr_top  = ex_hdr_bot - hdr_h;
	float main_panel_bot_np = ex_hdr_top - sec_gap;  // non-pack main deck panel bottom

	float panel_top = 164.0f * yScale;  // card area top (matches original standard)

	// ====== Layout computation ======
	int   lx, rows;
	float dx, main_dy = dy;

	if(deckBuilder.showing_pack) {
		// Pack mode: fill the full 160-630 panel with as many rows/cols as possible
		float pack_h = total_bot - panel_top;
		rows = (int)(pack_h / dy) + 1;
		if(rows < 4) rows = 4;
		// First pass: check if scrollbar is needed
		int lx_w = (int)((panel_w - cw) / dx_max) + 1;
		if(lx_w < 10) lx_w = 10;
		int min_lx = (mainsize + rows - 1) / (rows > 0 ? rows : 1);
		int lx_try = lx_w > min_lx ? lx_w : min_lx;
		int total_rows = (mainsize + lx_try - 1) / (lx_try > 0 ? lx_try : 1);
		bool need_scroll = (total_rows > rows);
		// If scrollbar needed, reduce available width (scrollbar at x=775-795)
		float avail_w = need_scroll ? (775.0f - 314.0f) * xScale : panel_w;
		lx_w = (int)((avail_w - cw) / dx_max) + 1;
		if(lx_w < 10) lx_w = 10;
		lx = lx_w > min_lx ? lx_w : min_lx;
		dx = (lx > 1) ? (avail_w - cw) / (lx - 1) : 0.0f;
		deckBuilder.layout.pack_scroll     = scrPackCards->isVisible();
		deckBuilder.layout.pack_scroll_pos = scrPackCards->getPos();
	} else {
		// Non-pack: fixed 10 cards per row, 41-60 cards expand downward
		float main_h = main_panel_bot_np - panel_top;
		lx = 10;
		rows = (mainsize + lx - 1) / lx;
		if(rows < 4) rows = 4;
		if(rows > 1) {
			float fit_dy = (main_h - ch - 4.0f * mul) / (rows - 1);
			if(fit_dy < main_dy)
				main_dy = fit_dy;
		}
		dx = (panel_w - cw) / (lx - 1);
		deckBuilder.layout.pack_scroll     = false;
		deckBuilder.layout.pack_scroll_pos = 0;
	}

	float main_panel_bot = deckBuilder.showing_pack ? total_bot : main_panel_bot_np;

	deckBuilder.layout.mul      = mul;
	deckBuilder.layout.cw       = cw;
	deckBuilder.layout.ch       = ch;
	deckBuilder.layout.dy       = main_dy;
	deckBuilder.layout.dx       = dx;
	deckBuilder.layout.lx       = lx;
	deckBuilder.layout.rows     = rows;
	deckBuilder.layout.left     = panel_left;
	deckBuilder.layout.top      = panel_top;
	deckBuilder.layout.sr_row_h  = 66.0f * mul;
	deckBuilder.layout.sr_top_px = 165.0f * yScale;

	irr::video::SColor deckPanelTop = gameConf.modern_ui ? 0xe618202e : 0x400000ff;
	irr::video::SColor deckPanelBot = gameConf.modern_ui ? 0xee131a26 : 0x40000000;
	irr::video::SColor deckHdrTop   = gameConf.modern_ui ? 0xf2212c3e : 0x400000ff;
	irr::video::SColor deckHdrBot   = gameConf.modern_ui ? 0xf21b2434 : 0x40000000;
	irr::video::SColor deckBorder   = gameConf.modern_ui ? 0xff38465e : 0xffffffff;
	irr::video::SColor deckHoverCol = gameConf.modern_ui ? 0xff38bdf8 : 0xffffffff;
	irr::video::SColor deckTextCol  = gameConf.modern_ui ? 0xfff1f5f9 : 0xffffffff;
	irr::video::SColor deckSubCol   = gameConf.modern_ui ? 0xff94a3b8 : 0xffffffff;
	irr::video::SColor deckShadCol  = gameConf.modern_ui ? 0x80000000 : 0xff000000;
	irr::video::SColor srHoverBg    = gameConf.modern_ui ? 0x550a84ff : 0x80000000;

	// ====== Main deck header (fixed position) ======
	driver->draw2DRectangle(Resize(310, 137, 410, 157), deckHdrTop, deckHdrTop, deckHdrBot, deckHdrBot);
	driver->draw2DRectangleOutline(Resize(309, 136, 410, 157), deckBorder);
	DrawShadowText(textFont, dataManager.GetSysString(deckBuilder.showing_pack ? 1477 : 1330), Resize(315, 137, 410, 157), Resize(1, 1, 1, 1), deckTextCol, deckShadCol, false, true);
	DrawShadowText(numFont, dataManager.GetNumString(mainsize), Resize(380, 138, 440, 158), Resize(1, 1, 1, 1), deckTextCol, deckShadCol, false, true);
	// ====== Main deck panel background (dynamic bottom) ======
	driver->draw2DRectangle(
		irr::core::recti((int)(310 * xScale), (int)(160 * yScale), (int)(797 * xScale), (int)main_panel_bot),
		deckPanelTop, deckPanelTop, deckPanelBot, deckPanelBot);
	driver->draw2DRectangleOutline(irr::core::recti(
		(int)(309 * xScale) - 1, (int)(159 * yScale) - 1,
		(int)(797 * xScale) + 1, (int)main_panel_bot + 1), deckBorder);

	// ====== Main deck / pack cards ======
	{
		int padding  = deckBuilder.layout.pack_scroll_pos * lx;
		int max_draw = rows * lx;
		for(int i = 0; i < mainsize - padding && i < max_draw; ++i) {
			int j   = i + padding;
			int col = i % lx;
			int row = i / lx;
			int sx  = (int)(panel_left + col * dx);
			int sy  = (int)(panel_top  + row * main_dy);
			DrawThumb(deckManager.current_deck.main[j], irr::core::vector2di(sx, sy), mul, deckBuilder.filterList);
			if(deckBuilder.hovered_pos == 1 && deckBuilder.hovered_seq == j)
				driver->draw2DRectangleOutline(irr::core::recti(sx - 1, sy - 1, sx + (int)cw + 1, sy + (int)ch + 1), deckHoverCol);
		}
	}

	if(!deckBuilder.showing_pack) {
		// ====== Main deck type count bar (fixed position in header) ======
		driver->draw2DRectangle(Resize(638, 137, 797, 157), deckHdrTop, deckHdrTop, deckHdrBot, deckHdrBot);
		driver->draw2DRectangleOutline(Resize(637, 136, 797, 157), deckBorder);
		if(imageManager.tCardType)
			driver->draw2DImage(imageManager.tCardType, ResizeCardHint(645, 136, 645+14+3/8, 156), irr::core::recti(0, 0, 23, 32), 0, 0, true);
		DrawShadowText(numFont, dataManager.GetNumString(deckManager.TypeCount(deckManager.current_deck.main, TYPE_MONSTER)), Resize(670, 138, 690, 158), Resize(0, 1, 1, 0), deckTextCol, deckShadCol, true, false);
		if(imageManager.tCardType)
			driver->draw2DImage(imageManager.tCardType, ResizeCardHint(695, 136, 695+14+3/8, 156), irr::core::recti(23, 0, 46, 32), 0, 0, true);
		DrawShadowText(numFont, dataManager.GetNumString(deckManager.TypeCount(deckManager.current_deck.main, TYPE_SPELL)), Resize(720, 138, 740, 158), Resize(0, 1, 1, 0), deckTextCol, deckShadCol, true, false);
		if(imageManager.tCardType)
			driver->draw2DImage(imageManager.tCardType, ResizeCardHint(745, 136, 745+14+3/8, 156), irr::core::recti(46, 0, 69, 32), 0, 0, true);
		DrawShadowText(numFont, dataManager.GetNumString(deckManager.TypeCount(deckManager.current_deck.main, TYPE_TRAP)), Resize(770, 138, 790, 158), Resize(0, 1, 1, 0), deckTextCol, deckShadCol, true, false);

		// ====== Dynamic layout helpers (logical-X * xScale, Y already in screen pixels) ======
		auto lrect = [&](float x1, float y1_px, float x2, float y2_px) {
			return irr::core::recti((int)(x1 * xScale), (int)y1_px, (int)(x2 * xScale), (int)y2_px);
		};
		auto hicon = [&](float cx_log, float mid_y_px, float hw_log, float hh_log) {
			return irr::core::recti(
				(int)(cx_log * xScale - hw_log * mul), (int)(mid_y_px - hh_log * mul),
				(int)(cx_log * xScale + hw_log * mul), (int)(mid_y_px + hh_log * mul));
		};
		float mid_ex = (ex_hdr_top + ex_hdr_bot) * 0.5f;
		float mid_sd = (sd_hdr_top + sd_hdr_bot) * 0.5f;

		// ====== Extra deck header (dynamic position) ======
		driver->draw2DRectangle(lrect(310, ex_hdr_top, 410, ex_hdr_bot), deckHdrTop, deckHdrTop, deckHdrBot, deckHdrBot);
		driver->draw2DRectangleOutline(lrect(309, ex_hdr_top - 1, 410, ex_hdr_bot + 1), deckBorder);
		DrawShadowText(textFont, dataManager.GetSysString(1331), lrect(315, ex_hdr_top, 410, ex_hdr_bot), Resize(1, 1, 1, 1), deckTextCol, deckShadCol, false, true);
		DrawShadowText(numFont, dataManager.GetNumString(deckManager.current_deck.extra.size()), lrect(380, ex_hdr_top, 440, ex_hdr_bot), Resize(1, 1, 1, 1), deckTextCol, deckShadCol, false, true);
		driver->draw2DRectangle(lrect(582, ex_hdr_top, 797, ex_hdr_bot), deckHdrTop, deckHdrTop, deckHdrBot, deckHdrBot);
		driver->draw2DRectangleOutline(lrect(581, ex_hdr_top - 1, 797, ex_hdr_bot + 1), deckBorder);
		if(imageManager.tCardType)
			driver->draw2DImage(imageManager.tCardType, hicon(602.0f, mid_ex, 7.0f, 10.0f), irr::core::recti(0, 32, 23, 64), 0, 0, true);
		DrawShadowText(numFont, dataManager.GetNumString(deckManager.TypeCount(deckManager.current_deck.extra, TYPE_FUSION)), lrect(620, ex_hdr_top, 640, ex_hdr_bot), Resize(0, 1, 1, 0), deckTextCol, deckShadCol, true, false);
		if(imageManager.tCardType)
			driver->draw2DImage(imageManager.tCardType, hicon(652.0f, mid_ex, 7.0f, 10.0f), irr::core::recti(23, 32, 46, 64), 0, 0, true);
		DrawShadowText(numFont, dataManager.GetNumString(deckManager.TypeCount(deckManager.current_deck.extra, TYPE_SYNCHRO)), lrect(670, ex_hdr_top, 690, ex_hdr_bot), Resize(0, 1, 1, 0), deckTextCol, deckShadCol, true, false);
		if(imageManager.tCardType)
			driver->draw2DImage(imageManager.tCardType, hicon(702.0f, mid_ex, 7.0f, 10.0f), irr::core::recti(46, 32, 69, 64), 0, 0, true);
		DrawShadowText(numFont, dataManager.GetNumString(deckManager.TypeCount(deckManager.current_deck.extra, TYPE_XYZ)), lrect(720, ex_hdr_top, 740, ex_hdr_bot), Resize(0, 1, 1, 0), deckTextCol, deckShadCol, true, false);
		if(imageManager.tCardType)
			driver->draw2DImage(imageManager.tCardType, hicon(752.0f, mid_ex, 7.0f, 10.0f), irr::core::recti(0, 64, 23, 96), 0, 0, true);
		DrawShadowText(numFont, dataManager.GetNumString(deckManager.TypeCount(deckManager.current_deck.extra, TYPE_LINK)), lrect(770, ex_hdr_top, 790, ex_hdr_bot), Resize(0, 1, 1, 0), deckTextCol, deckShadCol, true, false);

		// ====== Extra deck panel + cards (left-aligned, max spacing) ======
		driver->draw2DRectangle(lrect(310, ex_zone_top, 797, ex_zone_bot), deckPanelTop, deckPanelTop, deckPanelBot, deckPanelBot);
		driver->draw2DRectangleOutline(lrect(309, ex_zone_top - 1, 797, ex_zone_bot + 1), deckBorder);
		{
			int   n_extra   = (int)deckManager.current_deck.extra.size();
			int   max_at_dx = (int)((panel_w - cw) / dx_max) + 1;
			float ex_dx     = (n_extra <= 1) ? 0.0f
			                : (n_extra <= max_at_dx ? dx_max : (panel_w - cw) / (n_extra - 1));
			float ex_card_y = ex_zone_top + 3.0f * mul;
			deckBuilder.layout.ex_dx   = ex_dx;
			deckBuilder.layout.ex_left = panel_left;
			deckBuilder.layout.ex_top  = ex_zone_top;
			deckBuilder.layout.ex_bot  = ex_zone_bot;
			deckBuilder.layout.ex_lx   = n_extra;
			for(int i = 0; i < n_extra; ++i) {
				int sx = (int)(panel_left + i * ex_dx);
				int sy = (int)ex_card_y;
				DrawThumb(deckManager.current_deck.extra[i], irr::core::vector2di(sx, sy), mul, deckBuilder.filterList);
				if(deckBuilder.hovered_pos == 2 && deckBuilder.hovered_seq == i)
					driver->draw2DRectangleOutline(irr::core::recti(sx - 1, sy - 1, sx + (int)cw + 1, sy + (int)ch + 1), deckHoverCol);
			}
		}

		// ====== Side deck header (dynamic position) ======
		driver->draw2DRectangle(lrect(310, sd_hdr_top, 410, sd_hdr_bot), deckHdrTop, deckHdrTop, deckHdrBot, deckHdrBot);
		driver->draw2DRectangleOutline(lrect(309, sd_hdr_top - 1, 410, sd_hdr_bot + 1), deckBorder);
		DrawShadowText(textFont, dataManager.GetSysString(1332), lrect(315, sd_hdr_top, 410, sd_hdr_bot), Resize(1, 1, 1, 1), deckTextCol, deckShadCol, false, true);
		DrawShadowText(numFont, dataManager.GetNumString(deckManager.current_deck.side.size()), lrect(380, sd_hdr_top, 440, sd_hdr_bot), Resize(1, 1, 1, 1), deckTextCol, deckShadCol, false, true);
		driver->draw2DRectangle(lrect(638, sd_hdr_top, 797, sd_hdr_bot), deckHdrTop, deckHdrTop, deckHdrBot, deckHdrBot);
		driver->draw2DRectangleOutline(lrect(637, sd_hdr_top - 1, 797, sd_hdr_bot + 1), deckBorder);
		if(imageManager.tCardType)
			driver->draw2DImage(imageManager.tCardType, hicon(652.0f, mid_sd, 7.0f, 10.0f), irr::core::recti(0, 0, 23, 32), 0, 0, true);
		DrawShadowText(numFont, dataManager.GetNumString(deckManager.TypeCount(deckManager.current_deck.side, TYPE_MONSTER)), lrect(670, sd_hdr_top, 690, sd_hdr_bot), Resize(0, 1, 1, 0), deckTextCol, deckShadCol, true, false);
		if(imageManager.tCardType)
			driver->draw2DImage(imageManager.tCardType, hicon(702.0f, mid_sd, 7.0f, 10.0f), irr::core::recti(23, 0, 46, 32), 0, 0, true);
		DrawShadowText(numFont, dataManager.GetNumString(deckManager.TypeCount(deckManager.current_deck.side, TYPE_SPELL)), lrect(720, sd_hdr_top, 740, sd_hdr_bot), Resize(0, 1, 1, 0), deckTextCol, deckShadCol, true, false);
		if(imageManager.tCardType)
			driver->draw2DImage(imageManager.tCardType, hicon(752.0f, mid_sd, 7.0f, 10.0f), irr::core::recti(46, 0, 69, 32), 0, 0, true);
		DrawShadowText(numFont, dataManager.GetNumString(deckManager.TypeCount(deckManager.current_deck.side, TYPE_TRAP)), lrect(770, sd_hdr_top, 790, sd_hdr_bot), Resize(0, 1, 1, 0), deckTextCol, deckShadCol, true, false);

		// ====== Side deck panel + cards (left-aligned, max spacing) ======
		driver->draw2DRectangle(lrect(310, sd_zone_top, 797, sd_zone_bot), deckPanelTop, deckPanelTop, deckPanelBot, deckPanelBot);
		driver->draw2DRectangleOutline(lrect(309, sd_zone_top - 1, 797, sd_zone_bot + 1), deckBorder);
		{
			int   n_side    = (int)deckManager.current_deck.side.size();
			int   max_at_dx = (int)((panel_w - cw) / dx_max) + 1;
			float sd_dx     = (n_side <= 1) ? 0.0f
			                : (n_side <= max_at_dx ? dx_max : (panel_w - cw) / (n_side - 1));
			float sd_card_y = sd_zone_top + 3.0f * mul;
			deckBuilder.layout.sd_dx   = sd_dx;
			deckBuilder.layout.sd_left = panel_left;
			deckBuilder.layout.sd_top  = sd_zone_top;
			deckBuilder.layout.sd_bot  = sd_zone_bot;
			deckBuilder.layout.sd_lx   = n_side;
			for(int i = 0; i < n_side; ++i) {
				int sx = (int)(panel_left + i * sd_dx);
				int sy = (int)sd_card_y;
				DrawThumb(deckManager.current_deck.side[i], irr::core::vector2di(sx, sy), mul, deckBuilder.filterList);
				if(deckBuilder.hovered_pos == 3 && deckBuilder.hovered_seq == i)
					driver->draw2DRectangleOutline(irr::core::recti(sx - 1, sy - 1, sx + (int)cw + 1, sy + (int)ch + 1), deckHoverCol);
			}
		}
	}

	if(is_siding) {
		driver->draw2DRectangle(Resize(805, 10, 1020, 630), deckPanelTop, deckPanelTop, deckPanelBot, deckPanelBot);
		driver->draw2DRectangleOutline(Resize(804, 9, 1020, 630), deckBorder);
	} else {
		driver->draw2DRectangle(Resize(805, 137, 926, 157), deckHdrTop, deckHdrTop, deckHdrBot, deckHdrBot);
		driver->draw2DRectangleOutline(Resize(804, 136, 926, 157), deckBorder);
		DrawShadowText(textFont, dataManager.GetSysString(1333), Resize(810, 137, 915, 157), Resize(1, 1, 1, 1), deckTextCol, deckShadCol, false, true);
		DrawShadowText(numFont, deckBuilder.result_string, Resize(875, 137, 935, 157), Resize(1, 1, 1, 1), deckTextCol, deckShadCol, false, true);
		driver->draw2DRectangle(Resize(805, 160, 1020, 630), deckPanelTop, deckPanelTop, deckPanelBot, deckPanelBot);
		driver->draw2DRectangleOutline(Resize(804, 159, 1020, 630), deckBorder);
	}
	// ====== Search results (mul-based row height, text right after card) ======
	float sr_row_h   = deckBuilder.layout.sr_row_h;
	float sr_top_px  = deckBuilder.layout.sr_top_px;
	int   max_visible = deckBuilder.GetSearchResultMaxVisible();
	int   max_result  = gameConf.use_image_load_background_thread ? max_visible + 2 : max_visible;
	float tx_base  = 810.0f * xScale + cw + 6.0f * mul;
	float tx_right = 1019.0f * xScale;
	for(int i = 0; i < max_result && i + scrFilter->getPos() < (int)deckBuilder.results.size(); ++i) {
		const CardDataC* ptr = deckBuilder.results[i + scrFilter->getPos()];
		if(i >= max_visible) {
			imageManager.GetTextureThumb(ptr->code);
			break;
		}
		float row_y = sr_top_px + i * sr_row_h;
		if(deckBuilder.hovered_pos == 4 && deckBuilder.hovered_seq == (int)i)
			driver->draw2DRectangle(srHoverBg, irr::core::recti(
				(int)(806 * xScale), (int)row_y, (int)(1019 * xScale), (int)(row_y + sr_row_h)));
		DrawThumb(ptr, irr::core::vector2di((int)(810 * xScale), (int)row_y), mul, deckBuilder.filterList);
		auto trow = [&](int line) {
			return irr::core::recti(
				(int)tx_base,  (int)(row_y + line * 22.0f * mul),
				(int)tx_right, (int)(row_y + (line + 1) * 22.0f * mul));
		};
		const wchar_t* availBuffer = L"";
		if ((ptr->ot & AVAIL_OCGTCG) == AVAIL_OCG)
			availBuffer = L" [OCG]";
		else if ((ptr->ot & AVAIL_OCGTCG) == AVAIL_TCG)
			availBuffer = L" [TCG]";
		else if ((ptr->ot & AVAIL_CUSTOM) == AVAIL_CUSTOM)
			availBuffer = L" [Custom]";
		auto* deckNameFont = (gameConf.modern_ui && titleFont) ? titleFont : textFont;
		auto* deckSubFont = (gameConf.modern_ui && guiFont) ? guiFont : textFont;
		if(ptr->type & TYPE_MONSTER) {
			myswprintf(textBuffer, L"%ls", dataManager.GetName(ptr->code));
			DrawShadowText(deckNameFont, textBuffer, trow(0), Resize(1, 1, 0, 0), deckTextCol, deckShadCol);
			const wchar_t* form = L"\u2605";
			wchar_t adBuffer[32]{};
			wchar_t scaleBuffer[16]{};
			if(!(ptr->type & TYPE_LINK)) {
				if(ptr->type & TYPE_XYZ)
					form = L"\u2606";
				if(ptr->attack < 0 && ptr->defense < 0)
					myswprintf(adBuffer, L"?/?");
				else if(ptr->attack < 0)
					myswprintf(adBuffer, L"?/%d", ptr->defense);
				else if(ptr->defense < 0)
					myswprintf(adBuffer, L"%d/?", ptr->attack);
				else
					myswprintf(adBuffer, L"%d/%d", ptr->attack, ptr->defense);
			} else {
				form = L"LINK-";
				if(ptr->attack < 0)
					myswprintf(adBuffer, L"?/-");
				else
					myswprintf(adBuffer, L"%d/-", ptr->attack);
			}
			const auto& attribute = dataManager.FormatAttribute(ptr->attribute);
			const auto& race = dataManager.FormatRace(ptr->race);
			myswprintf(textBuffer, L"%ls/%ls %ls%d", attribute.c_str(), race.c_str(), form, ptr->level);
			DrawShadowText(deckSubFont, textBuffer, trow(1), Resize(1, 1, 0, 0), deckSubCol, deckShadCol);
			if(ptr->type & TYPE_PENDULUM) {
				myswprintf(scaleBuffer, L" %d/%d", ptr->lscale, ptr->rscale);
			}
			myswprintf(textBuffer, L"%ls%ls%ls", adBuffer, scaleBuffer, availBuffer);
			DrawShadowText(deckSubFont, textBuffer, trow(2), Resize(1, 1, 0, 0), deckSubCol, deckShadCol);
		} else {
			myswprintf(textBuffer, L"%ls", dataManager.GetName(ptr->code));
			DrawShadowText(deckNameFont, textBuffer, trow(0), Resize(1, 1, 0, 0), deckTextCol, deckShadCol);
			const auto& type = dataManager.FormatType(ptr->type);
			myswprintf(textBuffer, L"%ls", type.c_str());
			DrawShadowText(deckSubFont, textBuffer, trow(1), Resize(1, 1, 0, 0), deckSubCol, deckShadCol);
			myswprintf(textBuffer, L"%ls", availBuffer);
			DrawShadowText(deckSubFont, textBuffer, trow(2), Resize(1, 1, 0, 0), deckSubCol, deckShadCol);
		}
	}
	if(deckBuilder.is_draging) {
		int drag_half_w = (int)(CARD_THUMB_WIDTH * mul * 0.5f);
		int drag_half_h = (int)(CARD_THUMB_HEIGHT * mul * 0.5f);
		DrawThumb(deckBuilder.draging_pointer,
		          irr::core::vector2di(deckBuilder.dragx - drag_half_w,
		                               deckBuilder.dragy - drag_half_h),
		          mul, deckBuilder.filterList);
	}
}
namespace {
struct ZoneQuadBatch {
	std::vector<irr::video::S3DVertex> verts;
	std::vector<irr::u16> indices;

	void clear() {
		verts.clear();
		indices.clear();
	}

	void flush(irr::video::IVideoDriver* driver) {
		if(indices.empty())
			return;
		static const irr::video::SMaterial mat = []() {
			irr::video::SMaterial m;
			m.Lighting = false;
			m.ZBuffer = irr::video::ECFN_DISABLED;
			m.ZWriteEnable = irr::video::EZW_OFF;
			m.BackfaceCulling = false;
			m.MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;
			return m;
		}();
		driver->setMaterial(mat);
		driver->draw2DVertexPrimitiveList(
			verts.data(), static_cast<irr::u32>(verts.size()),
			indices.data(), static_cast<irr::u32>(indices.size() / 3),
			irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLES, irr::video::EIT_16BIT);
		clear();
	}

	void addRect(irr::video::IVideoDriver* driver, irr::s32 x1, irr::s32 y1, irr::s32 x2, irr::s32 y2,
		irr::video::SColor col, const irr::core::recti& clipBounds) {
		if(col.getAlpha() == 0)
			return;
		if(x1 < clipBounds.UpperLeftCorner.X) x1 = clipBounds.UpperLeftCorner.X;
		if(y1 < clipBounds.UpperLeftCorner.Y) y1 = clipBounds.UpperLeftCorner.Y;
		if(x2 > clipBounds.LowerRightCorner.X) x2 = clipBounds.LowerRightCorner.X;
		if(y2 > clipBounds.LowerRightCorner.Y) y2 = clipBounds.LowerRightCorner.Y;
		if(x1 >= x2 || y1 >= y2)
			return;
		if(verts.size() + 4 > 65532)
			flush(driver);
		const irr::u16 base = static_cast<irr::u16>(verts.size());
		const irr::f32 fx1 = static_cast<irr::f32>(x1);
		const irr::f32 fy1 = static_cast<irr::f32>(y1);
		const irr::f32 fx2 = static_cast<irr::f32>(x2);
		const irr::f32 fy2 = static_cast<irr::f32>(y2);
		verts.emplace_back(fx1, fy1, 0.0f, 0.0f, 0.0f, 1.0f, col, 0.0f, 0.0f);
		verts.emplace_back(fx2, fy1, 0.0f, 0.0f, 0.0f, 1.0f, col, 0.0f, 0.0f);
		verts.emplace_back(fx2, fy2, 0.0f, 0.0f, 0.0f, 1.0f, col, 0.0f, 0.0f);
		verts.emplace_back(fx1, fy2, 0.0f, 0.0f, 0.0f, 1.0f, col, 0.0f, 0.0f);
		indices.push_back(base);
		indices.push_back(static_cast<irr::u16>(base + 1));
		indices.push_back(static_cast<irr::u16>(base + 2));
		indices.push_back(base);
		indices.push_back(static_cast<irr::u16>(base + 2));
		indices.push_back(static_cast<irr::u16>(base + 3));
	}
};

ZoneQuadBatch& GetZoneQuadBatch() {
	static ZoneQuadBatch batch;
	return batch;
}

irr::core::recti ZoneResolveClipBounds(irr::video::IVideoDriver* driver, const irr::core::recti* clip) {
	const auto rt = driver->getCurrentRenderTargetSize();
	irr::core::recti bounds(0, 0, static_cast<irr::s32>(rt.Width), static_cast<irr::s32>(rt.Height));
	if(clip)
		bounds.clipAgainst(*clip);
	return bounds;
}

void ZoneDrawRoundedFill(irr::video::IVideoDriver* driver, const irr::core::recti& r, irr::s32 rad,
	irr::video::SColor col, const irr::core::recti* clip, bool roundTop, bool roundBottom) {
	if(col.getAlpha() == 0 || r.getWidth() <= 0 || r.getHeight() <= 0)
		return;
	irr::core::recti bounds = ZoneResolveClipBounds(driver, clip);
	if(!bounds.isValid() || bounds.getWidth() <= 0 || bounds.getHeight() <= 0 || !r.isRectCollided(bounds))
		return;
	rad = std::max<irr::s32>(0, std::min<irr::s32>(rad, std::min(r.getWidth() / 2, r.getHeight() / 2)));
	if(rad == 0 || (!roundTop && !roundBottom)) {
		driver->draw2DRectangle(col, r, clip);
		return;
	}
	auto& batch = GetZoneQuadBatch();
	batch.clear();
	const irr::s32 topR = roundTop ? rad : 0;
	const irr::s32 botR = roundBottom ? rad : 0;
	if(r.UpperLeftCorner.Y + topR < r.LowerRightCorner.Y - botR) {
		batch.addRect(driver,
			r.UpperLeftCorner.X, r.UpperLeftCorner.Y + topR,
			r.LowerRightCorner.X, r.LowerRightCorner.Y - botR, col, bounds);
	}
	const float radF = static_cast<float>(rad);
	for(irr::s32 dy = 0; dy < rad; ++dy) {
		const float cy = radF - 0.5f - static_cast<float>(dy);
		const float dxSq = radF * radF - cy * cy;
		const float insetF = radF - (dxSq > 0.0f ? sqrtf(dxSq) : 0.0f);
		const irr::s32 insetI = static_cast<irr::s32>(ceilf(insetF));
		const float edgeCov = static_cast<float>(insetI) - insetF;
		const irr::s32 xL = r.UpperLeftCorner.X + insetI;
		const irr::s32 xR = r.LowerRightCorner.X - insetI;
		const irr::u32 aa = (insetI > 0 && edgeCov > 0.02f) ? static_cast<irr::u32>(col.getAlpha() * edgeCov + 0.5f) : 0;
		const irr::video::SColor edgeCol(aa, col.getRed(), col.getGreen(), col.getBlue());
		auto emitRow = [&](irr::s32 y) {
			if(y < bounds.UpperLeftCorner.Y || y >= bounds.LowerRightCorner.Y)
				return;
			if(xL < xR)
				batch.addRect(driver, xL, y, xR, y + 1, col, bounds);
			if(aa > 0) {
				if(xL - 1 >= r.UpperLeftCorner.X)
					batch.addRect(driver, xL - 1, y, xL, y + 1, edgeCol, bounds);
				if(xR < r.LowerRightCorner.X)
					batch.addRect(driver, xR, y, xR + 1, y + 1, edgeCol, bounds);
			}
		};
		if(roundTop)
			emitRow(r.UpperLeftCorner.Y + dy);
		if(roundBottom)
			emitRow(r.LowerRightCorner.Y - 1 - dy);
	}
	batch.flush(driver);
}

void ZoneDrawRoundedBorder(irr::video::IVideoDriver* driver, const irr::core::recti& r, irr::s32 rad,
	irr::video::SColor col, const irr::core::recti* clip) {
	if(col.getAlpha() == 0 || r.getWidth() < 2 || r.getHeight() < 2)
		return;
	irr::core::recti bounds = ZoneResolveClipBounds(driver, clip);
	if(!bounds.isValid() || bounds.getWidth() <= 0 || bounds.getHeight() <= 0 || !r.isRectCollided(bounds))
		return;
	rad = std::max<irr::s32>(0, std::min<irr::s32>(rad, std::min(r.getWidth() / 2, r.getHeight() / 2)));
	auto& batch = GetZoneQuadBatch();
	batch.clear();
	if(r.UpperLeftCorner.X + rad < r.LowerRightCorner.X - rad) {
		batch.addRect(driver, r.UpperLeftCorner.X + rad, r.UpperLeftCorner.Y, r.LowerRightCorner.X - rad, r.UpperLeftCorner.Y + 1, col, bounds);
		batch.addRect(driver, r.UpperLeftCorner.X + rad, r.LowerRightCorner.Y - 1, r.LowerRightCorner.X - rad, r.LowerRightCorner.Y, col, bounds);
	}
	if(r.UpperLeftCorner.Y + rad < r.LowerRightCorner.Y - rad) {
		batch.addRect(driver, r.UpperLeftCorner.X, r.UpperLeftCorner.Y + rad, r.UpperLeftCorner.X + 1, r.LowerRightCorner.Y - rad, col, bounds);
		batch.addRect(driver, r.LowerRightCorner.X - 1, r.UpperLeftCorner.Y + rad, r.LowerRightCorner.X, r.LowerRightCorner.Y - rad, col, bounds);
	}
	if(rad > 0) {
		const float radF = static_cast<float>(rad);
		const float ringR = radF - 0.5f;
		const float rOuter = ringR + 1.0f;
		const float rInner = std::max(0.0f, ringR - 1.0f);
		for(irr::s32 dy = 0; dy < rad; ++dy) {
			const float cy = radF - 0.5f - static_cast<float>(dy);
			const float outSq = rOuter * rOuter - cy * cy;
			const float maxCx = outSq > 0.0f ? sqrtf(outSq) : 0.0f;
			const float minCx = (rInner > cy) ? sqrtf(rInner * rInner - cy * cy) : 0.0f;
			const irr::s32 pxMin = std::max<irr::s32>(0, static_cast<irr::s32>(floorf(radF - 0.5f - maxCx)));
			const irr::s32 pxMax = std::min<irr::s32>(rad - 1, static_cast<irr::s32>(ceilf(radF - 0.5f - minCx)));
			const irr::s32 ty = r.UpperLeftCorner.Y + dy;
			const irr::s32 by = r.LowerRightCorner.Y - 1 - dy;
			for(irr::s32 px = pxMin; px <= pxMax; ++px) {
				const float cx = radF - 0.5f - static_cast<float>(px);
				const float dist = sqrtf(cx * cx + cy * cy);
				const float cov = 1.0f - fabsf(dist - ringR);
				if(cov <= 0.02f)
					continue;
				const irr::u32 aa = static_cast<irr::u32>(col.getAlpha() * cov + 0.5f);
				if(aa == 0)
					continue;
				const irr::video::SColor pCol(aa, col.getRed(), col.getGreen(), col.getBlue());
				const irr::s32 lx = r.UpperLeftCorner.X + px;
				const irr::s32 rx = r.LowerRightCorner.X - 1 - px;
				batch.addRect(driver, lx, ty, lx + 1, ty + 1, pCol, bounds);
				batch.addRect(driver, rx, ty, rx + 1, ty + 1, pCol, bounds);
				batch.addRect(driver, lx, by, lx + 1, by + 1, pCol, bounds);
				batch.addRect(driver, rx, by, rx + 1, by + 1, pCol, bounds);
			}
		}
	}
	batch.flush(driver);
}

void ZoneDrawSoftShadow(irr::video::IVideoDriver* driver, const irr::core::recti& r, irr::s32 rad,
	const irr::core::recti* clip = nullptr) {
	for(irr::s32 i = 4; i >= 1; --i) {
		irr::core::recti sr(
			r.UpperLeftCorner.X - i,
			r.UpperLeftCorner.Y - i + 3,
			r.LowerRightCorner.X + i,
			r.LowerRightCorner.Y + i + 3);
		const irr::u32 alpha = static_cast<irr::u32>(40 - i * 7);
		ZoneDrawRoundedFill(driver, sr, rad + i, irr::video::SColor(alpha, 2, 6, 16), clip);
	}
}

void ZoneDrawCloseCross(irr::video::IVideoDriver* driver, const irr::core::recti& r,
	irr::video::SColor col, const irr::core::recti* clip = nullptr) {
	if(col.getAlpha() == 0 || r.getWidth() < 4 || r.getHeight() < 4)
		return;
	irr::core::recti bounds = ZoneResolveClipBounds(driver, clip);
	if(!bounds.isValid() || bounds.getWidth() <= 0 || bounds.getHeight() <= 0 || !r.isRectCollided(bounds))
		return;
	const float cx = 0.5f * static_cast<float>(r.UpperLeftCorner.X + r.LowerRightCorner.X);
	const float cy = 0.5f * static_cast<float>(r.UpperLeftCorner.Y + r.LowerRightCorner.Y);
	const float boxSz = static_cast<float>(std::min(r.getWidth(), r.getHeight()));
	const float arm = std::max(3.5f, boxSz * 0.23f);
	const float halfThick = std::max(0.85f, boxSz * 0.038f);
	const float halfDiag = arm * 1.41421356f;
	const float invSqrt2 = 0.70710678f;
	const float pad = arm + halfThick + 1.5f;
	const irr::s32 xMin = std::max<irr::s32>(bounds.UpperLeftCorner.X, static_cast<irr::s32>(floorf(cx - pad)));
	const irr::s32 xMax = std::min<irr::s32>(bounds.LowerRightCorner.X - 1, static_cast<irr::s32>(ceilf(cx + pad)));
	const irr::s32 yMin = std::max<irr::s32>(bounds.UpperLeftCorner.Y, static_cast<irr::s32>(floorf(cy - pad)));
	const irr::s32 yMax = std::min<irr::s32>(bounds.LowerRightCorner.Y - 1, static_cast<irr::s32>(ceilf(cy + pad)));
	if(xMin > xMax || yMin > yMax)
		return;
	auto& batch = GetZoneQuadBatch();
	batch.clear();
	for(irr::s32 py = yMin; py <= yMax; ++py) {
		const float dy = static_cast<float>(py) + 0.5f - cy;
		for(irr::s32 px = xMin; px <= xMax; ++px) {
			const float dx = static_cast<float>(px) + 0.5f - cx;
			float t1 = (dx + dy) * invSqrt2;
			if(t1 < -halfDiag) t1 = -halfDiag;
			else if(t1 > halfDiag) t1 = halfDiag;
			const float ux1 = dx - t1 * invSqrt2;
			const float uy1 = dy - t1 * invSqrt2;
			const float d1 = sqrtf(ux1 * ux1 + uy1 * uy1);

			float t2 = (dx - dy) * invSqrt2;
			if(t2 < -halfDiag) t2 = -halfDiag;
			else if(t2 > halfDiag) t2 = halfDiag;
			const float ux2 = dx - t2 * invSqrt2;
			const float uy2 = dy + t2 * invSqrt2;
			const float d2 = sqrtf(ux2 * ux2 + uy2 * uy2);

			const float dist = std::min(d1, d2);
			const float cov = halfThick + 0.5f - dist;
			if(cov <= 0.02f)
				continue;
			const float clamped = (cov >= 1.0f) ? 1.0f : cov;
			const irr::u32 aa = static_cast<irr::u32>(col.getAlpha() * clamped + 0.5f);
			if(aa == 0)
				continue;
			batch.addRect(driver, px, py, px + 1, py + 1,
				irr::video::SColor(aa, col.getRed(), col.getGreen(), col.getBlue()), bounds);
		}
	}
	batch.flush(driver);
}

void ZoneDrawHeaderIcon(irr::video::IVideoDriver* driver, const irr::core::recti& box, int kind, irr::video::SColor col) {
	irr::s32 rad = std::max<irr::s32>(4, box.getWidth() / 4);
	ZoneDrawRoundedFill(driver, box, rad, irr::video::SColor(232, 28, 42, 68));
	ZoneDrawRoundedBorder(driver, box, rad, irr::video::SColor(165, 96, 124, 168));
	irr::s32 cx = (box.UpperLeftCorner.X + box.LowerRightCorner.X) / 2;
	irr::s32 cy = (box.UpperLeftCorner.Y + box.LowerRightCorner.Y) / 2;
	irr::s32 r = std::max<irr::s32>(4, box.getWidth() * 30 / 100);
	if(kind == 0) {
		// 已展示：加粗菱形 + 实心核
		for(irr::s32 dr = 0; dr <= 1; ++dr) {
			irr::s32 rr = std::max<irr::s32>(2, r - dr);
			driver->draw2DLine(irr::core::position2di(cx, cy - rr), irr::core::position2di(cx + rr, cy), col);
			driver->draw2DLine(irr::core::position2di(cx + rr, cy), irr::core::position2di(cx, cy + rr), col);
			driver->draw2DLine(irr::core::position2di(cx, cy + rr), irr::core::position2di(cx - rr, cy), col);
			driver->draw2DLine(irr::core::position2di(cx - rr, cy), irr::core::position2di(cx, cy - rr), col);
		}
		irr::s32 core = std::max<irr::s32>(1, r / 4);
		driver->draw2DRectangle(col, irr::core::recti(cx - core, cy - core, cx + core + 1, cy + core + 1));
	} else if(kind == 1) {
		// 表侧额外：实心向上三角
		irr::s32 topY = cy - r;
		irr::s32 botY = cy + std::max<irr::s32>(3, r * 3 / 4);
		irr::s32 triH = std::max<irr::s32>(1, botY - topY);
		irr::core::recti bounds = ZoneResolveClipBounds(driver, nullptr);
		auto& batch = GetZoneQuadBatch();
		batch.clear();
		for(irr::s32 y = topY; y <= botY; ++y) {
			irr::s32 halfW = (y - topY) * r / triH;
			batch.addRect(driver, cx - halfW, y, cx + halfW + 1, y + 1, col, bounds);
		}
		batch.flush(driver);
	} else if(kind == 2) {
		// 除外：加粗右上斜箭头
		irr::s32 d = std::max<irr::s32>(4, r - 1);
		irr::s32 th = std::max<irr::s32>(2, box.getWidth() / 11);
		for(irr::s32 o = 0; o < th; ++o) {
			driver->draw2DLine(irr::core::position2di(cx - d + o, cy + d), irr::core::position2di(cx + d, cy - d + o), col);
			if(o > 0)
				driver->draw2DLine(irr::core::position2di(cx - d, cy + d - o), irr::core::position2di(cx + d - o, cy - d), col);
		}
		driver->draw2DRectangle(col, irr::core::recti(cx - d / 4, cy - d, cx + d + 1, cy - d + th));
		driver->draw2DRectangle(col, irr::core::recti(cx + d + 1 - th, cy - d, cx + d + 1, cy + d / 4 + 1));
	} else {
		// 墓地：三层加粗堆叠横杠
		irr::s32 hw = std::max<irr::s32>(4, r);
		irr::s32 th = std::max<irr::s32>(2, box.getWidth() / 10);
		irr::s32 step = std::max<irr::s32>(th + 2, r * 2 / 3);
		for(int k = -1; k <= 1; ++k) {
			irr::s32 y = cy + k * step - th / 2;
			driver->draw2DRectangle(col, irr::core::recti(cx - hw, y, cx + hw + 1, y + th));
		}
	}
}
} // namespace

void Game::DrawSetcodeDrawer() {
	irr::core::recti panelRect = GetSetcodeDrawerRect();
	float uiScale = std::min(xScale, yScale);
	irr::s32 fontH = static_cast<irr::s32>(guiFont->getDimension(L"A").Height);
	irr::s32 headerH = std::max<irr::s32>(30, fontH + 12);
	bool hasTabs = setcode_drawer_tabs.size() > 1;
	irr::s32 tabBarH = hasTabs ? std::max<irr::s32>(26, fontH + 10) : 0;
	irr::s32 rowH = std::max<irr::s32>(fontH * 3 + 12, static_cast<irr::s32>(56 * uiScale + 0.5f));
	irr::s32 sbW = std::max<irr::s32>(8, static_cast<irr::s32>(8 * uiScale + 0.5f));

	irr::s32 panelRad = std::min<irr::s32>(14, std::max<irr::s32>(6, static_cast<irr::s32>(8 * uiScale + 0.5f)));
	irr::s32 cardRad = std::min<irr::s32>(10, std::max<irr::s32>(4, static_cast<irr::s32>(6 * uiScale + 0.5f)));
	irr::s32 ctrlRad = std::min<irr::s32>(8, std::max<irr::s32>(4, static_cast<irr::s32>(5 * uiScale + 0.5f)));

	auto drawRoundedFill = [&](const irr::core::recti& r, irr::s32 rad, irr::video::SColor col,
		const irr::core::recti* clip = nullptr, bool roundTop = true, bool roundBottom = true) {
		ZoneDrawRoundedFill(driver, r, rad, col, clip, roundTop, roundBottom);
	};
	auto drawRoundedBorder = [&](const irr::core::recti& r, irr::s32 rad, irr::video::SColor col,
		const irr::core::recti* clip = nullptr) {
		ZoneDrawRoundedBorder(driver, r, rad, col, clip);
	};

	// 背景底板（圆角深蓝毛玻璃）
	drawRoundedFill(panelRect, panelRad, irr::video::SColor(236, 14, 21, 34));

	// 顶栏（仅顶部圆角，严丝合缝内嵌于外框）
	irr::core::recti headerRect(panelRect.UpperLeftCorner.X + 1, panelRect.UpperLeftCorner.Y + 1,
		panelRect.LowerRightCorner.X - 1, panelRect.UpperLeftCorner.Y + headerH);
	drawRoundedFill(headerRect, std::max<irr::s32>(0, panelRad - 1), irr::video::SColor(242, 20, 31, 48), nullptr, true, false);
	driver->draw2DRectangle(irr::video::SColor(110, 76, 98, 126),
		irr::core::recti(headerRect.UpperLeftCorner.X + 4, headerRect.LowerRightCorner.Y - 1, headerRect.LowerRightCorner.X - 4, headerRect.LowerRightCorner.Y));

	// 标题左侧青色装饰竖条（与左侧卡名框呼应）
	irr::s32 accentH = std::max<irr::s32>(12, fontH);
	irr::s32 accentY = headerRect.UpperLeftCorner.Y + (headerRect.getHeight() - accentH) / 2;
	drawRoundedFill(irr::core::recti(headerRect.UpperLeftCorner.X + 8, accentY, headerRect.UpperLeftCorner.X + 11, accentY + accentH),
		1, irr::video::SColor(240, 56, 189, 248));

	// 关闭按钮 ×（圆角 + 悬停红光）
	irr::s32 closeSize = headerH - 8;
	irr::core::recti closeRect(headerRect.LowerRightCorner.X - closeSize - 6, headerRect.UpperLeftCorner.Y + 4,
		headerRect.LowerRightCorner.X - 6, headerRect.LowerRightCorner.Y - 4);
	irr::video::SColor closeBg = setcode_drawer_hover_close
		? irr::video::SColor(235, 84, 31, 46)
		: irr::video::SColor(200, 30, 41, 59);
	irr::video::SColor closeBorder = setcode_drawer_hover_close
		? irr::video::SColor(255, 251, 90, 104)
		: irr::video::SColor(165, 86, 108, 136);
	irr::video::SColor closeFg = setcode_drawer_hover_close
		? irr::video::SColor(255, 255, 255, 255)
		: irr::video::SColor(255, 226, 232, 240);
	drawRoundedFill(closeRect, ctrlRad, closeBg);
	drawRoundedBorder(closeRect, ctrlRad, closeBorder);
	ZoneDrawCloseCross(driver, closeRect, closeFg);

	// 顶栏标题 + 总数
	auto* drawerHdrFont = titleFont ? titleFont : guiFont;
	auto* drawerSubFont = zoneMiniFont ? zoneMiniFont : guiFont;
	wchar_t titleBuf[256];
	myswprintf(titleBuf, L"%ls (%zu)", setcode_drawer_title.c_str(), setcode_drawer_cards.size());
	irr::core::recti titleRect(headerRect.UpperLeftCorner.X + 17, headerRect.UpperLeftCorner.Y,
		closeRect.UpperLeftCorner.X - 6, headerRect.LowerRightCorner.Y);
	drawerHdrFont->drawUstring(titleBuf, titleRect, irr::video::SColor(255, 248, 250, 252), false, true, &titleRect);

	// 多字段圆角标签栏（仅在 >=2 个字段时显示）
	irr::core::recti tabBarRect(panelRect.UpperLeftCorner.X + 5, headerRect.LowerRightCorner.Y + 4,
		panelRect.LowerRightCorner.X - 5, headerRect.LowerRightCorner.Y + tabBarH);
	if(hasTabs) {
		irr::s32 n = static_cast<irr::s32>(setcode_drawer_tabs.size());
		irr::s32 gap = 4;
		irr::s32 totalW = tabBarRect.getWidth() - gap * (n - 1);
		irr::s32 tabW = std::max<irr::s32>(1, totalW / n);
		for(irr::s32 t = 0; t < n; ++t) {
			irr::s32 tx1 = tabBarRect.UpperLeftCorner.X + t * (tabW + gap);
			irr::s32 tx2 = (t == n - 1) ? tabBarRect.LowerRightCorner.X : (tx1 + tabW);
			irr::core::recti tr(tx1, tabBarRect.UpperLeftCorner.Y, tx2, tabBarRect.LowerRightCorner.Y);
			bool isActive = (static_cast<size_t>(t) == setcode_drawer_tab_index);
			bool isTabHover = (t == setcode_drawer_hover_tab);
			irr::video::SColor tBg = isActive
				? irr::video::SColor(235, 22, 68, 108)
				: (isTabHover ? irr::video::SColor(220, 34, 52, 78) : irr::video::SColor(185, 18, 29, 46));
			irr::video::SColor tBorder = isActive
				? irr::video::SColor(235, 56, 189, 248)
				: (isTabHover ? irr::video::SColor(190, 125, 211, 252) : irr::video::SColor(125, 71, 85, 105));
			irr::video::SColor tText = isActive
				? irr::video::SColor(255, 248, 250, 252)
				: (isTabHover ? irr::video::SColor(255, 226, 232, 240) : irr::video::SColor(220, 148, 163, 184));
			drawRoundedFill(tr, ctrlRad, tBg);
			drawRoundedBorder(tr, ctrlRad, tBorder);
			irr::core::recti textClip(tr.UpperLeftCorner.X + 3, tr.UpperLeftCorner.Y, tr.LowerRightCorner.X - 3, tr.LowerRightCorner.Y);
			guiFont->drawUstring(setcode_drawer_tabs[t].title.c_str(), textClip, tText, true, true, &textClip);
		}
	}

	// 列表区
	irr::s32 listTop = hasTabs ? (tabBarRect.LowerRightCorner.Y + 4) : (headerRect.LowerRightCorner.Y + 4);
	irr::core::recti listRect(panelRect.UpperLeftCorner.X + 5, listTop,
		panelRect.LowerRightCorner.X - sbW - 7, panelRect.LowerRightCorner.Y - 5);
	irr::s32 listH = std::max<irr::s32>(1, listRect.getHeight());
	irr::s32 totalH = static_cast<irr::s32>(setcode_drawer_cards.size()) * rowH;
	irr::s32 maxScroll = std::max<irr::s32>(0, totalH - listH);
	setcode_drawer_scroll = std::max<irr::s32>(0, std::min<irr::s32>(setcode_drawer_scroll, maxScroll));

	auto& datas = dataManager.GetDataTable();
	irr::s32 firstIdx = std::max<irr::s32>(0, setcode_drawer_scroll / rowH);
	irr::s32 lastIdx = std::min<irr::s32>(static_cast<irr::s32>(setcode_drawer_cards.size()) - 1, (setcode_drawer_scroll + listH) / rowH);
	irr::s32 pad = 5;
	irr::s32 thumbH = std::max<irr::s32>(36, rowH - pad * 2);
	irr::s32 thumbW = static_cast<irr::s32>(thumbH * 177.0f / 254.0f + 0.5f);

	for(irr::s32 idx = firstIdx; idx <= lastIdx; ++idx) {
		uint32_t code = setcode_drawer_cards[idx];
		irr::s32 ry = listRect.UpperLeftCorner.Y + idx * rowH - setcode_drawer_scroll;
		irr::core::recti rowRect(listRect.UpperLeftCorner.X, ry + 2, listRect.LowerRightCorner.X, ry + rowH - 2);

		bool isSelected = (code == setcode_drawer_selected || code == showingcode);
		bool isHovered = (idx == setcode_drawer_hover);
		irr::video::SColor bgCol = isSelected
			? irr::video::SColor(235, 22, 46, 78)
			: (isHovered ? irr::video::SColor(225, 28, 41, 61) : irr::video::SColor(180, 19, 29, 45));
		drawRoundedFill(rowRect, cardRad, bgCol, &listRect);
		if(isSelected)
			drawRoundedBorder(rowRect, cardRad, irr::video::SColor(225, 56, 189, 248), &listRect);
		else if(isHovered)
			drawRoundedBorder(rowRect, cardRad, irr::video::SColor(150, 125, 211, 252), &listRect);
		else
			drawRoundedBorder(rowRect, cardRad, irr::video::SColor(75, 76, 98, 126), &listRect);

		// 卡图缩略图
		irr::core::recti thumbRect(rowRect.UpperLeftCorner.X + pad, rowRect.UpperLeftCorner.Y + (rowRect.getHeight() - thumbH) / 2,
			rowRect.UpperLeftCorner.X + pad + thumbW, rowRect.UpperLeftCorner.Y + (rowRect.getHeight() + thumbH) / 2);
		irr::video::ITexture* tex = imageManager.GetTextureThumb(code);
		if(tex) {
			Draw2DImageFiltered(driver, tex, thumbRect, &listRect, true);
		}

		// 右侧文字信息
		irr::s32 tx = thumbRect.LowerRightCorner.X + 7;
		irr::s32 tr = rowRect.LowerRightCorner.X - 5;
		irr::s32 lineStep = std::max<irr::s32>(fontH + 1, (rowRect.getHeight() - 6) / 3);
		irr::s32 ty = rowRect.UpperLeftCorner.Y + 3;

		irr::core::recti nameRect(tx, ty, tr, ty + lineStep);
		irr::core::recti sub1Rect(tx, ty + lineStep, tr, ty + lineStep * 2);
		irr::core::recti sub2Rect(tx, ty + lineStep * 2, tr, rowRect.LowerRightCorner.Y - 2);
		irr::core::recti nameClip = nameRect; nameClip.clipAgainst(listRect);
		irr::core::recti sub1Clip = sub1Rect; sub1Clip.clipAgainst(listRect);
		irr::core::recti sub2Clip = sub2Rect; sub2Clip.clipAgainst(listRect);

		const wchar_t* cname = dataManager.GetName(code);
		if(cname && nameClip.isValid())
			guiFont->drawUstring(cname, nameRect, irr::video::SColor(255, 248, 250, 252), false, true, &nameClip);

		auto cit = datas.find(code);
		if(cit != datas.end()) {
			const auto& cd = cit->second;
			wchar_t line1[128]{};
			wchar_t line2[128]{};
			if(cd.type & TYPE_MONSTER) {
				const auto& attr = dataManager.FormatAttribute(cd.attribute);
				const auto& race = dataManager.FormatRace(cd.race);
				if(cd.type & TYPE_LINK) {
					myswprintf(line1, L"%ls/%ls  LINK-%d", attr.c_str(), race.c_str(), cd.level);
					if(cd.attack < 0)
						myswprintf(line2, L"?/-");
					else
						myswprintf(line2, L"%d/-", cd.attack);
				} else {
					const wchar_t* star = (cd.type & TYPE_XYZ) ? L"\u2606" : L"\u2605";
					myswprintf(line1, L"%ls/%ls  %ls%d", attr.c_str(), race.c_str(), star, cd.level);
					if(cd.attack < 0 && cd.defense < 0)
						myswprintf(line2, L"?/?");
					else if(cd.attack < 0)
						myswprintf(line2, L"?/%d", cd.defense);
					else if(cd.defense < 0)
						myswprintf(line2, L"%d/?", cd.attack);
					else
						myswprintf(line2, L"%d/%d", cd.attack, cd.defense);
				}
			} else {
				const auto& tp = dataManager.FormatType(cd.type);
				myswprintf(line1, L"[%ls]", tp.c_str());
			}
			if(line1[0] && sub1Clip.isValid())
				drawerSubFont->drawUstring(line1, sub1Rect, irr::video::SColor(255, 125, 211, 252), false, true, &sub1Clip);
			if(line2[0] && sub2Clip.isValid())
				drawerSubFont->drawUstring(line2, sub2Rect, irr::video::SColor(255, 245, 208, 138), false, true, &sub2Clip);
		}
	}

	// 右侧胶囊滚动条
	if(maxScroll > 0) {
		irr::core::recti sbTrack(panelRect.LowerRightCorner.X - sbW - 4, listRect.UpperLeftCorner.Y,
			panelRect.LowerRightCorner.X - 4, listRect.LowerRightCorner.Y);
		irr::s32 sbRad = std::max<irr::s32>(2, sbW / 2);
		drawRoundedFill(sbTrack, sbRad, irr::video::SColor(115, 30, 41, 59));
		irr::s32 thumbH = std::max<irr::s32>(24, static_cast<irr::s32>(static_cast<float>(listH) * listH / totalH));
		irr::s32 thumbY = sbTrack.UpperLeftCorner.Y + static_cast<irr::s32>(static_cast<float>(setcode_drawer_scroll) / maxScroll * (listH - thumbH));
		irr::core::recti sbThumb(sbTrack.UpperLeftCorner.X + 1, thumbY, sbTrack.LowerRightCorner.X - 1, thumbY + thumbH);
		drawRoundedFill(sbThumb, std::max<irr::s32>(2, sbThumb.getWidth() / 2),
			setcode_drawer_dragging ? irr::video::SColor(240, 56, 189, 248) : irr::video::SColor(195, 100, 149, 237));
	}

	// 外框圆角描边最后绘制，统一包住顶栏与主体（与 wInfos 边框同色系）
	drawRoundedBorder(panelRect, panelRad, irr::video::SColor(205, 76, 98, 126));
}

void Game::DrawDuelPanelsBack() {
	if(zone_layout_size != window_size || leave_btn_deck_mode)
		LayoutMiniControlBar();
	zone_summary_active = true;

	ZoneSummaryLayout L = GetZoneSummaryLayout();

	// 1. 顶部迷你操作条底板
	bool showDuelCtrl = btnLeaveGame && btnLeaveGame->isVisible();
	bool showReplayCtrl = wReplayControl && wReplayControl->isVisible();
	if(showDuelCtrl || showReplayCtrl) {
		bool hasSecondRow = showReplayCtrl || (btnChainIgnore && btnChainIgnore->isVisible());
		const auto& cRect = hasSecondRow ? L.ctrlFull : L.ctrlCompact;
		ZoneDrawRoundedFill(driver, cRect, L.panelRad, irr::video::SColor(238, 17, 26, 44));
		ZoneDrawRoundedBorder(driver, cRect, L.panelRad, irr::video::SColor(195, 82, 104, 140));
	}

	// 2. 上方常驻「卡片信息」底板与滚动条凹槽轨道
	if(duel_cardinfo_docked && wDuelCardInfo && wDuelCardInfo->isVisible()) {
		ZoneDrawRoundedFill(driver, L.cardInfo, L.panelRad, irr::video::SColor(240, 18, 25, 39));
		if(stText && stText->isVisible()) {
			irr::s32 sepY = stText->getAbsolutePosition().UpperLeftCorner.Y - 4;
			irr::s32 pad = std::max<irr::s32>(8, static_cast<irr::s32>(std::max(1u, window_size.Width) * 14.0f / 2560.0f + 0.5f));
			if(sepY > L.cardInfo.UpperLeftCorner.Y + 20) {
				driver->draw2DRectangle(irr::video::SColor(68, 76, 98, 128),
					irr::core::recti(L.cardInfo.UpperLeftCorner.X + pad, sepY, L.cardInfo.LowerRightCorner.X - pad, sepY + 1));
			}
		}
		if(!gameConf.modern_ui && scrCardText && scrCardText->isVisible() && scrCardText->getMax() > 0) {
			auto sbRc = scrCardText->getAbsolutePosition();
			irr::s32 trackRad = std::max<irr::s32>(3, sbRc.getWidth() / 3);
			ZoneDrawRoundedFill(driver, sbRc, trackRad, irr::video::SColor(145, 26, 39, 60));
			ZoneDrawRoundedBorder(driver, sbRc, trackRad, irr::video::SColor(125, 76, 104, 142));
		}
		ZoneDrawRoundedBorder(driver, L.cardInfo, L.panelRad, irr::video::SColor(200, 72, 92, 122));
	}
	
	// 3. 牌桌 M1 下方「取消操作 / 完成选择」深色垫底（防亮色透空场地卡图吃字）
	if(btnCancelOrFinish && btnCancelOrFinish->isVisible()) {
		auto rc = btnCancelOrFinish->getAbsolutePosition();
		irr::s32 rad = std::max<irr::s32>(3, L.btnRad - 1);
		ZoneDrawRoundedFill(driver, rc, rad, irr::video::SColor(232, 20, 28, 42));
	}
}

void Game::DrawCardInfoLockVisuals() {
	if(!cardinfo_locked || !IsCardInfoVisible() || showingcode <= 0)
		return;

	// 「系列」按钮正上方的小巧圆角挂锁按钮（蓝青配色，仅锁定态亮起，点击可一键解锁）
	const irr::core::recti pinRc = GetCardInfoPinRect();
	if(pinRc.getWidth() <= 0 || pinRc.getHeight() <= 0)
		return;

	const irr::s32 rad = std::max<irr::s32>(3, std::min<irr::s32>(5, pinRc.getHeight() / 3));
	const irr::video::SColor bgCol = cardinfo_pin_hovered
		? irr::video::SColor(195, 26, 98, 160)
		: irr::video::SColor(165, 20, 76, 124);
	const irr::video::SColor borderCol(235, 56, 189, 248);
	const irr::video::SColor iconCol(255, 186, 230, 253);

	ZoneDrawRoundedFill(driver, pinRc, rad, bgCol);
	ZoneDrawRoundedBorder(driver, pinRc, rad, borderCol);

	// 精致缩小挂锁图标（细线条 + 圆弧顶锁梁）
	const irr::s32 side = std::max<irr::s32>(9, std::min(pinRc.getWidth(), pinRc.getHeight()) - 6);
	const irr::s32 cx = (pinRc.UpperLeftCorner.X + pinRc.LowerRightCorner.X) / 2;
	const irr::s32 cy = (pinRc.UpperLeftCorner.Y + pinRc.LowerRightCorner.Y) / 2;
	const irr::s32 stroke = (side >= 16) ? 2 : 1;

	const irr::s32 bodyW = std::max<irr::s32>(7, (side * 66) / 100);
	const irr::s32 bodyH = std::max<irr::s32>(5, (side * 46) / 100);
	const irr::s32 shackleH = std::max<irr::s32>(4, (side * 38) / 100);
	const irr::s32 totalH = bodyH + shackleH;
	const irr::s32 topY = cy - totalH / 2;
	const irr::s32 bodyTop = topY + shackleH;
	const irr::s32 bodyLeft = cx - bodyW / 2;

	// 锁体（小圆角）
	const irr::core::recti bodyRc(bodyLeft, bodyTop, bodyLeft + bodyW, bodyTop + bodyH);
	ZoneDrawRoundedFill(driver, bodyRc, 1, iconCol);

	// 锁孔细节（中央精致暗点）
	if(bodyW >= 7 && bodyH >= 5) {
		const irr::s32 kw = stroke;
		const irr::s32 kh = std::max<irr::s32>(2, bodyH / 2);
		driver->draw2DRectangle(irr::video::SColor(235, 14, 28, 48),
			irr::core::recti(cx - kw / 2, bodyTop + (bodyH - kh) / 2, cx - kw / 2 + kw, bodyTop + (bodyH - kh) / 2 + kh));
	}

	// 锁梁（圆拱 U 型：顶横梁左右内缩 1px 呈现柔和弧顶）
	const irr::s32 shackleW = std::max<irr::s32>(5, bodyW - 2);
	const irr::s32 shackleLeft = cx - shackleW / 2;
	const irr::s32 shackleRight = shackleLeft + shackleW;
	driver->draw2DRectangle(iconCol, irr::core::recti(shackleLeft + 1, topY, shackleRight - 1, topY + stroke));
	driver->draw2DRectangle(iconCol, irr::core::recti(shackleLeft, topY + 1, shackleLeft + stroke, bodyTop + 1));
	driver->draw2DRectangle(iconCol, irr::core::recti(shackleRight - stroke, topY + 1, shackleRight, bodyTop + 1));
}

void Game::DrawHintMsg() {
	if(!stHintMsg || !stHintMsg->isVisible())
		return;
	const wchar_t* txt = stHintMsg->getText();
	if(!txt || !txt[0])
		return;

	const float uiScale = std::min(xScale, yScale);
	auto* font = titleFont ? titleFont : guiFont;
	const irr::s32 padX = std::max<irr::s32>(12, static_cast<irr::s32>(16.0f * uiScale + 0.5f));
	const irr::s32 fontH = font ? static_cast<irr::s32>(font->getDimension(L"选择").Height)
		: std::max<irr::s32>(14, static_cast<irr::s32>(15.0f * uiScale + 0.5f));
	const irr::s32 txtW = font ? static_cast<irr::s32>(font->getDimension(txt).Width) : 0;
	const irr::s32 accentH = std::max<irr::s32>(2, static_cast<irr::s32>(2.5f * uiScale + 0.5f));

	const irr::s32 fixedW = static_cast<irr::s32>(270.0f * uiScale + 0.5f);
	const irr::s32 maxW = std::max<irr::s32>(fixedW, static_cast<irr::s32>(620.0f * xScale + 0.5f));
	const irr::s32 boxW = std::min<irr::s32>(maxW, std::max<irr::s32>(fixedW, txtW + padX * 2));
	const irr::s32 boxH = std::max<irr::s32>(
		static_cast<irr::s32>(30.0f * uiScale + 0.5f),
		fontH + accentH + std::max<irr::s32>(10, static_cast<irr::s32>(12.0f * uiScale + 0.5f)));

	const irr::s32 cx = static_cast<irr::s32>(660.0f * xScale + 0.5f);
	const irr::s32 top = static_cast<irr::s32>(60.0f * yScale + 0.5f);
	const irr::core::recti box(cx - boxW / 2, top, cx - boxW / 2 + boxW, top + boxH);
	const irr::s32 rad = std::min<irr::s32>(12, std::max<irr::s32>(7, static_cast<irr::s32>(9.0f * uiScale + 0.5f)));

	// 柔和向下落影 + 外圈淡蓝青微光
	ZoneDrawSoftShadow(driver, box, rad);
	const irr::core::recti halo(
		box.UpperLeftCorner.X - 1, box.UpperLeftCorner.Y - 1,
		box.LowerRightCorner.X + 1, box.LowerRightCorner.Y + 1);
	ZoneDrawRoundedBorder(driver, halo, rad + 1, irr::video::SColor(56, 56, 189, 248));

	// 深海军蓝玻璃底板
	ZoneDrawRoundedFill(driver, box, rad, irr::video::SColor(242, 16, 25, 43));

	// 顶部蓝青强调光条（与全套暗色弹窗视觉统一）
	const irr::s32 accentInset = std::max<irr::s32>(6, rad);
	if(box.getWidth() > accentInset * 2 + 8) {
		const irr::core::recti topBar(
			box.UpperLeftCorner.X + accentInset,
			box.UpperLeftCorner.Y + 1,
			box.LowerRightCorner.X - accentInset,
			box.UpperLeftCorner.Y + 1 + accentH);
		ZoneDrawRoundedFill(driver, topBar, std::max<irr::s32>(1, accentH / 2),
			irr::video::SColor(235, 56, 189, 248), nullptr, false, true);
	}

	// 蓝青圆角细描边
	ZoneDrawRoundedBorder(driver, box, rad, irr::video::SColor(195, 56, 160, 224));

	// 居中冰白提示文案
	if(font) {
		const irr::core::recti textRc(
			box.UpperLeftCorner.X + padX,
			box.UpperLeftCorner.Y + accentH + 1,
			box.LowerRightCorner.X - padX,
			box.LowerRightCorner.Y);
		font->drawUstring(txt, textRc, irr::video::SColor(255, 241, 245, 249), true, true, &textRc);
	}
}

void Game::DrawZoneSummary() {
	if(!wInfos || !wInfos->isVisible() || wInfos->getActiveTab() != 0)
		return;

	ZoneSummaryLayout L = GetZoneSummaryLayout();
	auto* hdrFont = guiFont;
	auto* miniFont = zoneMiniFont ? zoneMiniFont : guiFont;
	bool isViewer = dInfo.isReplay || dInfo.player_type == 7;
	bool isOpp = (zone_view_player == 1);
	irr::s32 hPad = std::max<irr::s32>(4, static_cast<irr::s32>(std::max(1u, window_size.Width) * 8.0f / 2560.0f + 0.5f));

	// 1. 页签栏右侧：全局 [我方 | 对手] 切换胶囊
	{
		irr::core::recti outer(L.globalToggleMe.UpperLeftCorner.X - 2, L.globalToggleMe.UpperLeftCorner.Y - 2,
			L.globalToggleOpp.LowerRightCorner.X + 2, L.globalToggleOpp.LowerRightCorner.Y + 2);
		irr::s32 outerRad = std::max<irr::s32>(5, L.btnRad);
		irr::s32 pillRad = std::max<irr::s32>(4, outerRad - 2);
		ZoneDrawRoundedFill(driver, outer, outerRad, irr::video::SColor(238, 13, 20, 34));
		ZoneDrawRoundedBorder(driver, outer, outerRad, irr::video::SColor(185, 74, 94, 126));

		bool meHover = (zone_hover_panel == 4 && zone_hover_part == 2);
		bool oppHover = (zone_hover_panel == 4 && zone_hover_part == 3);
		if(!isOpp) {
			ZoneDrawRoundedFill(driver, L.globalToggleMe, pillRad, irr::video::SColor(246, 22, 76, 122));
			ZoneDrawRoundedBorder(driver, L.globalToggleMe, pillRad, irr::video::SColor(245, 56, 189, 248));
			if(oppHover)
				ZoneDrawRoundedFill(driver, L.globalToggleOpp, pillRad, irr::video::SColor(135, 50, 22, 32));
		} else {
			ZoneDrawRoundedFill(driver, L.globalToggleOpp, pillRad, irr::video::SColor(245, 84, 31, 46));
			ZoneDrawRoundedBorder(driver, L.globalToggleOpp, pillRad, irr::video::SColor(245, 251, 90, 104));
			if(meHover)
				ZoneDrawRoundedFill(driver, L.globalToggleMe, pillRad, irr::video::SColor(135, 22, 60, 96));
		}
		if(hdrFont) {
			hdrFont->drawUstring(L"我方", L.globalToggleMe,
				!isOpp ? irr::video::SColor(255, 240, 249, 255) : (meHover ? irr::video::SColor(245, 203, 224, 242) : irr::video::SColor(235, 148, 163, 184)),
				true, true, &L.globalToggleMe);
			hdrFont->drawUstring(L"对手", L.globalToggleOpp,
				isOpp ? irr::video::SColor(255, 255, 236, 241) : (oppHover ? irr::video::SColor(245, 255, 224, 229) : irr::video::SColor(235, 148, 163, 184)),
				true, true, &L.globalToggleOpp);
		}
	}

	auto drawTexFit = [&](irr::video::ITexture* tex, const irr::core::recti& dst) {
		if(!tex)
			return;
		Draw2DImageFiltered(driver, tex, dst, nullptr, true);
	};

	auto drawCardTile = [&](irr::video::ITexture* tex, const irr::core::recti& baseRc, bool hovered,
		bool dimFacedown, const wchar_t* cornerTag, irr::video::SColor tagBg, irr::video::SColor tagBorder) {
		irr::core::recti rc = baseRc;
		if(hovered) {
			rc.UpperLeftCorner.Y -= L.hoverLift;
			rc.LowerRightCorner.Y -= L.hoverLift;
			irr::core::recti glow(rc.UpperLeftCorner.X - 2, rc.UpperLeftCorner.Y - 2,
				rc.LowerRightCorner.X + 2, rc.LowerRightCorner.Y + 2);
			ZoneDrawRoundedBorder(driver, glow, 3, irr::video::SColor(150, 250, 216, 89));
		}
		if(tex)
			drawTexFit(tex, rc);
		else
			driver->draw2DRectangle(irr::video::SColor(220, 26, 38, 58), rc);
		if(dimFacedown)
			driver->draw2DRectangle(irr::video::SColor(120, 8, 12, 22), rc);
		if(hovered) {
			irr::core::recti rim(rc.UpperLeftCorner.X - 1, rc.UpperLeftCorner.Y - 1,
				rc.LowerRightCorner.X + 1, rc.LowerRightCorner.Y + 1);
			ZoneDrawRoundedBorder(driver, rim, 2, irr::video::SColor(255, 254, 232, 118));
		} else {
			ZoneDrawRoundedBorder(driver, rc, 0, irr::video::SColor(180, 12, 18, 30));
		}
		if(cornerTag && cornerTag[0] && miniFont && rc.getWidth() >= 28) {
			auto d = miniFont->getDimension(cornerTag);
			irr::s32 tw = std::min<irr::s32>(rc.getWidth() - 4, static_cast<irr::s32>(d.Width) + 6);
			irr::s32 th = std::max<irr::s32>(12, static_cast<irr::s32>(d.Height) + 2);
			irr::core::recti tr(rc.LowerRightCorner.X - tw - 2, rc.LowerRightCorner.Y - th - 2,
				rc.LowerRightCorner.X - 2, rc.LowerRightCorner.Y - 2);
			ZoneDrawRoundedFill(driver, tr, 3, tagBg);
			ZoneDrawRoundedBorder(driver, tr, 3, tagBorder);
			miniFont->drawUstring(cornerTag, tr, irr::video::SColor(255, 244, 249, 255), true, true, &tr);
		}
	};

	auto drawOverflowTile = [&](irr::video::ITexture* underTex, const irr::core::recti& rc, int extra, bool hovered, bool oppTone) {
		if(underTex)
			drawTexFit(underTex, rc);
		driver->draw2DRectangle(oppTone
			? (hovered ? irr::video::SColor(235, 84, 31, 46) : irr::video::SColor(235, 50, 22, 32))
			: (hovered ? irr::video::SColor(180, 16, 28, 46) : irr::video::SColor(204, 10, 18, 32)), rc);
		irr::video::SColor borderCol = oppTone
			? (hovered ? irr::video::SColor(255, 251, 90, 104) : irr::video::SColor(220, 251, 90, 104))
			: (hovered ? irr::video::SColor(255, 56, 189, 248) : irr::video::SColor(200, 56, 189, 248));
		irr::video::SColor subCol = oppTone
			? irr::video::SColor(242, 255, 224, 229)
			: irr::video::SColor(242, 147, 214, 248);
		if(hovered) {
			irr::core::recti glow(rc.UpperLeftCorner.X - 1, rc.UpperLeftCorner.Y - 1,
				rc.LowerRightCorner.X + 1, rc.LowerRightCorner.Y + 1);
			ZoneDrawRoundedBorder(driver, glow, 4, irr::video::SColor(120, borderCol.getRed(), borderCol.getGreen(), borderCol.getBlue()));
		}
		ZoneDrawRoundedBorder(driver, rc, 3, borderCol);
		wchar_t moreBuf[32];
		myswprintf(moreBuf, L"+%d张", extra);
		irr::s32 h = rc.getHeight();
		irr::core::recti topRc(rc.UpperLeftCorner.X, rc.UpperLeftCorner.Y + h * 18 / 100,
			rc.LowerRightCorner.X, rc.UpperLeftCorner.Y + h * 56 / 100);
		irr::core::recti botRc(rc.UpperLeftCorner.X, rc.UpperLeftCorner.Y + h * 58 / 100,
			rc.LowerRightCorner.X, rc.UpperLeftCorner.Y + h * 86 / 100);
		if(hdrFont)
			hdrFont->drawUstring(moreBuf, topRc, irr::video::SColor(255, 242, 249, 255), true, true, &rc);
		if(miniFont && rc.getWidth() >= 28)
			miniFont->drawUstring(L"查看", botRc, subCol, true, true, &rc);
	};

	// 2. 第 1 行：已展示（固定盯对手，方案 A 整局只读历史）
	{
		const auto& m = L.reveal;
		auto* tagFont = miniFont;
		ZoneDrawRoundedFill(driver, m.panel, L.panelRad, irr::video::SColor(232, 19, 29, 48));
		irr::s32 cy = (m.header.UpperLeftCorner.Y + m.header.LowerRightCorner.Y) / 2;
		irr::core::recti iconRc(m.panel.UpperLeftCorner.X + hPad, cy - L.iconSize / 2,
			m.panel.UpperLeftCorner.X + hPad + L.iconSize, cy + L.iconSize / 2);
		ZoneDrawHeaderIcon(driver, iconRc, 0, irr::video::SColor(255, 245, 208, 138));

		irr::s32 oppTxtW = tagFont ? static_cast<irr::s32>(tagFont->getDimension(L"对手").Width) : m.countBadge.getWidth();
		irr::s32 tagW = std::max<irr::s32>(m.countBadge.getWidth() + 4, oppTxtW + std::max<irr::s32>(8, hPad * 2));
		irr::s32 tagGap = std::max<irr::s32>(4, hPad / 2);
		irr::core::recti oppTag(m.countBadge.UpperLeftCorner.X - tagW - tagGap,
			m.countBadge.UpperLeftCorner.Y, m.countBadge.UpperLeftCorner.X - tagGap,
			m.countBadge.LowerRightCorner.Y);
		irr::core::recti titleRc(iconRc.LowerRightCorner.X + std::max<irr::s32>(4, hPad * 3 / 5),
			m.header.UpperLeftCorner.Y, oppTag.UpperLeftCorner.X - 6, m.header.LowerRightCorner.Y);
		if(hdrFont)
			hdrFont->drawUstring(L"已展示", titleRc, irr::video::SColor(255, 244, 248, 252), false, true, &titleRc);

		ZoneDrawRoundedFill(driver, oppTag, std::max<irr::s32>(4, L.btnRad - 2), irr::video::SColor(235, 50, 22, 32));
		ZoneDrawRoundedBorder(driver, oppTag, std::max<irr::s32>(4, L.btnRad - 2), irr::video::SColor(235, 251, 90, 104));
		if(tagFont)
			tagFont->drawUstring(L"对手", oppTag, irr::video::SColor(255, 255, 224, 229), true, true, &m.header);

		size_t dispCount = isViewer ? 0 : zone_revealed_cards.size();
		bool revEmpty = (dispCount == 0);
		bool cntHover = !revEmpty && ((zone_hover_panel == 0 && zone_hover_part == 4) || zone_reveal_drawer_open);
		wchar_t cntBuf[16];
		myswprintf(cntBuf, L"%zu", dispCount);
		ZoneDrawRoundedFill(driver, m.countBadge, std::max<irr::s32>(4, L.btnRad - 1),
			revEmpty ? irr::video::SColor(215, 26, 35, 52) : irr::video::SColor(238, 48, 40, 32));
		ZoneDrawRoundedBorder(driver, m.countBadge, std::max<irr::s32>(4, L.btnRad - 1),
			revEmpty ? irr::video::SColor(115, 82, 96, 122)
				: (cntHover ? irr::video::SColor(255, 245, 208, 138) : irr::video::SColor(175, 196, 158, 76)));
		if(hdrFont)
			hdrFont->drawUstring(cntBuf, m.countBadge,
				revEmpty ? irr::video::SColor(175, 148, 163, 184) : irr::video::SColor(255, 252, 222, 146),
				true, true, &m.countBadge);

		driver->draw2DRectangle(irr::video::SColor(58, 86, 112, 148),
			irr::core::recti(m.panel.UpperLeftCorner.X + hPad, m.header.LowerRightCorner.Y,
				m.panel.LowerRightCorner.X - hPad, m.header.LowerRightCorner.Y + 1));

		if(revEmpty) {
			irr::core::recti emptyRc(m.panel.UpperLeftCorner.X + hPad, m.header.LowerRightCorner.Y + 2,
				m.panel.LowerRightCorner.X - hPad, m.panel.LowerRightCorner.Y - 2);
			if(guiFont)
				guiFont->drawUstring(isViewer ? L"回放/观战中不启用本功能" : L"暂无已展示手卡",
					emptyRc, irr::video::SColor(165, 148, 163, 184), true, true, &emptyRc);
		} else {
			int total = static_cast<int>(zone_revealed_cards.size());
			int maxSlots = m.cols * m.rows;
			bool hasOverflow = total > maxSlots;
			int shown = hasOverflow ? (maxSlots - 1) : total;
			auto drawRevPill = [&](const wchar_t* text, bool topLeft, const irr::core::recti& cardRc,
				irr::video::SColor bg, irr::video::SColor bd, irr::video::SColor fg) {
				if(!text || !text[0] || !tagFont || cardRc.getWidth() < 28)
					return;
				auto d = tagFont->getDimension(text);
				irr::s32 padX = (cardRc.getWidth() <= 36)
					? 2
					: std::max<irr::s32>(5, static_cast<irr::s32>(std::max(1u, window_size.Width) * 10.0f / 2560.0f + 0.5f));
				irr::s32 tw = std::min<irr::s32>(cardRc.getWidth() - 4, static_cast<irr::s32>(d.Width) + padX);
				irr::s32 rawTh = static_cast<irr::s32>(d.Height) * 92 / 100 + (cardRc.getHeight() >= 80 ? 2 : 1);
				irr::s32 maxTh = std::max<irr::s32>(12, cardRc.getHeight() * 34 / 100);
				irr::s32 th = std::max<irr::s32>(12, std::min<irr::s32>(rawTh, maxTh));
				irr::core::recti tr = topLeft
					? irr::core::recti(cardRc.UpperLeftCorner.X + 2, cardRc.UpperLeftCorner.Y + 2,
						cardRc.UpperLeftCorner.X + 2 + tw, cardRc.UpperLeftCorner.Y + 2 + th)
					: irr::core::recti(cardRc.LowerRightCorner.X - tw - 2, cardRc.LowerRightCorner.Y - th - 2,
						cardRc.LowerRightCorner.X - 2, cardRc.LowerRightCorner.Y - 2);
				ZoneDrawRoundedFill(driver, tr, 3, bg);
				ZoneDrawRoundedBorder(driver, tr, 3, bd);
				tagFont->drawUstring(text, tr, fg, true, true, &cardRc);
			};
			auto drawRevAt = [&](int i, bool hov) {
				const auto& item = zone_revealed_cards[total - 1 - i];
				bool isCurTurn = (dInfo.turn > 0 && item.turn == dInfo.turn);
				irr::core::recti baseRc = m.GetSlotRect(i);
				drawCardTile(imageManager.GetTexture(item.code, true), baseRc, hov, false, nullptr,
					irr::video::SColor(0, 0, 0, 0), irr::video::SColor(0, 0, 0, 0));
				irr::core::recti rc = baseRc;
				if(hov) {
					rc.UpperLeftCorner.Y -= L.hoverLift;
					rc.LowerRightCorner.Y -= L.hoverLift;
				} else if(!isCurTurn) {
					driver->draw2DRectangle(irr::video::SColor(56, 8, 13, 24), rc);
				}
				if(item.turn > 0) {
					wchar_t turnBuf[16];
					myswprintf(turnBuf, L"T%d", item.turn);
					irr::video::SColor tbBg = isCurTurn ? irr::video::SColor(238, 22, 36, 58) : irr::video::SColor(226, 15, 23, 38);
					irr::video::SColor tbBd = isCurTurn ? irr::video::SColor(240, 245, 208, 138) : irr::video::SColor(168, 114, 132, 158);
					irr::video::SColor tbFg = isCurTurn ? irr::video::SColor(255, 255, 250, 232) : irr::video::SColor(238, 204, 214, 230);
					drawRevPill(turnBuf, true, rc, tbBg, tbBd, tbFg);
				}
				const wchar_t* srcTag = (item.tag == 1) ? L"展示" : (item.tag == 2 ? L"回收" : L"检索");
				irr::u32 bgA = (isCurTurn || hov) ? 235 : 214;
				irr::video::SColor sBg = (item.tag == 1)
					? irr::video::SColor(bgA, 122, 72, 14)
					: (item.tag == 2 ? irr::video::SColor(bgA, 14, 98, 90) : irr::video::SColor(bgA, 12, 86, 118));
				irr::video::SColor sBd = (item.tag == 1)
					? irr::video::SColor(225, 245, 200, 96)
					: (item.tag == 2 ? irr::video::SColor(225, 94, 214, 198) : irr::video::SColor(225, 56, 189, 248));
				irr::video::SColor sFg = (item.tag == 1)
					? irr::video::SColor(255, 255, 246, 214)
					: (item.tag == 2 ? irr::video::SColor(255, 226, 252, 248) : irr::video::SColor(255, 232, 248, 255));
				drawRevPill(srcTag, false, rc, sBg, sBd, sFg);
			};
			int hoveredIdx = (zone_hover_panel == 0 && zone_hover_part == 1) ? zone_hover_slot : -1;
			for(int i = 0; i < shown; ++i) {
				if(i != hoveredIdx)
					drawRevAt(i, false);
			}
			if(hasOverflow) {
				const auto& under = zone_revealed_cards[total - 1 - shown];
				bool ovHover = (hoveredIdx == maxSlots - 1) || zone_reveal_drawer_open;
				drawOverflowTile(imageManager.GetTexture(under.code, true), m.GetSlotRect(maxSlots - 1), total - shown, ovHover, true);
			}
			if(hoveredIdx >= 0 && hoveredIdx < shown)
				drawRevAt(hoveredIdx, true);
		}
		ZoneDrawRoundedBorder(driver, m.panel, L.panelRad, irr::video::SColor(185, 84, 106, 142));
	}

	// 3. 第 2、3 行：表侧额外(3) / 除外(5) / 墓地(8×2)，跟随全局阵营色
	irr::video::SColor panelBorder = isOpp
		? irr::video::SColor(220, 251, 90, 104)
		: irr::video::SColor(200, 56, 189, 248);
	irr::video::SColor iconCol = isOpp
		? irr::video::SColor(255, 251, 90, 104)
		: irr::video::SColor(255, 56, 189, 248);
	irr::video::SColor badgeBg = isOpp
		? irr::video::SColor(235, 50, 22, 32)
		: irr::video::SColor(240, 24, 48, 78);
	irr::video::SColor badgeFg = isOpp
		? irr::video::SColor(255, 255, 224, 229)
		: irr::video::SColor(255, 224, 244, 255);

	auto drawPilePanel = [&](int panelIdx, const ZonePanelMetrics& m, int iconKind, const wchar_t* title, int location) {
		ZoneDrawRoundedFill(driver, m.panel, L.panelRad, irr::video::SColor(232, 19, 29, 48));
		irr::s32 cy = (m.header.UpperLeftCorner.Y + m.header.LowerRightCorner.Y) / 2;
		irr::core::recti iconRc(m.panel.UpperLeftCorner.X + hPad, cy - L.iconSize / 2,
			m.panel.UpperLeftCorner.X + hPad + L.iconSize, cy + L.iconSize / 2);
		ZoneDrawHeaderIcon(driver, iconRc, iconKind, iconCol);

		irr::core::recti titleRc(iconRc.LowerRightCorner.X + std::max<irr::s32>(4, hPad * 3 / 5),
			m.header.UpperLeftCorner.Y, m.countBadge.UpperLeftCorner.X - 6, m.header.LowerRightCorner.Y);
		if(hdrFont && titleRc.getWidth() > 4)
			hdrFont->drawUstring(title, titleRc, irr::video::SColor(255, 244, 248, 252), false, true, &titleRc);

		std::vector<ClientCard*> faceupExtra;
		const std::vector<ClientCard*>* vecPtr = nullptr;
		if(location == LOCATION_GRAVE)
			vecPtr = &dField.grave[zone_view_player];
		else if(location == LOCATION_REMOVED)
			vecPtr = &dField.remove[zone_view_player];
		else {
			faceupExtra = GetZoneFaceupExtra(zone_view_player);
			vecPtr = &faceupExtra;
		}
		const auto& vec = *vecPtr;

		bool isEmpty = vec.empty();
		bool cntHover = !isEmpty && (zone_hover_panel == panelIdx && zone_hover_part == 4);
		irr::video::SColor curBadgeBg = isEmpty ? irr::video::SColor(215, 26, 35, 52) : badgeBg;
		irr::video::SColor curBadgeFg = isEmpty ? irr::video::SColor(175, 148, 163, 184) : badgeFg;
		irr::video::SColor badgeBorder = isEmpty
			? irr::video::SColor(115, 82, 96, 122)
			: (isOpp
				? (cntHover ? irr::video::SColor(255, 251, 90, 104) : irr::video::SColor(235, 251, 90, 104))
				: (cntHover ? irr::video::SColor(255, 56, 189, 248) : irr::video::SColor(235, 56, 189, 248)));
		wchar_t cntBuf[16];
		myswprintf(cntBuf, L"%zu", vec.size());
		ZoneDrawRoundedFill(driver, m.countBadge, std::max<irr::s32>(4, L.btnRad - 1), curBadgeBg);
		ZoneDrawRoundedBorder(driver, m.countBadge, std::max<irr::s32>(4, L.btnRad - 1), badgeBorder);
		if(hdrFont)
			hdrFont->drawUstring(cntBuf, m.countBadge, curBadgeFg, true, true, &m.countBadge);

		driver->draw2DRectangle(irr::video::SColor(58, 86, 112, 148),
			irr::core::recti(m.panel.UpperLeftCorner.X + hPad, m.header.LowerRightCorner.Y,
				m.panel.LowerRightCorner.X - hPad, m.header.LowerRightCorner.Y + 1));

		if(location == LOCATION_GRAVE && dField.cant_check_grave && !isViewer) {
			irr::core::recti msgRc(m.panel.UpperLeftCorner.X + hPad, m.header.LowerRightCorner.Y + 2,
				m.panel.LowerRightCorner.X - hPad, m.panel.LowerRightCorner.Y - 2);
			if(guiFont)
				guiFont->drawUstring(L"暂不可查看", msgRc, irr::video::SColor(165, 148, 163, 184), true, true, &msgRc);
			ZoneDrawRoundedBorder(driver, m.panel, L.panelRad, panelBorder);
			return;
		}

		int total = static_cast<int>(vec.size());
		if(total == 0) {
			irr::core::recti emptyRc(m.panel.UpperLeftCorner.X + hPad, m.header.LowerRightCorner.Y + 2,
				m.panel.LowerRightCorner.X - hPad, m.panel.LowerRightCorner.Y - 2);
			if(guiFont)
				guiFont->drawUstring(L"暂无", emptyRc, irr::video::SColor(165, 148, 163, 184), true, true, &emptyRc);
			ZoneDrawRoundedBorder(driver, m.panel, L.panelRad, panelBorder);
			return;
		}
		int maxSlots = m.cols * m.rows;
		bool hasOverflow = total > maxSlots;
		int shown = hasOverflow ? (maxSlots - 1) : total;
		int coverIdx = isOpp ? 1 : 0;

		auto resolveCardTex = [&](ClientCard* card, bool& dimFd) -> irr::video::ITexture* {
			dimFd = false;
			bool isFd = card && (card->position & POS_FACEDOWN) != 0;
			bool hidden = !card || card->code == 0 || (isFd && isOpp && !dInfo.isReplay);
			if(hidden)
				return imageManager.tCover[coverIdx] ? imageManager.tCover[coverIdx] : imageManager.tButtonFacedown[coverIdx];
			dimFd = isFd;
			return imageManager.GetTexture(card->code, true);
		};

		int hoveredIdx = (zone_hover_panel == panelIdx && zone_hover_part == 1) ? zone_hover_slot : -1;
		for(int i = 0; i < shown; ++i) {
			if(i == hoveredIdx)
				continue;
			bool dimFd = false;
			auto* tex = resolveCardTex(vec[total - 1 - i], dimFd);
			drawCardTile(tex, m.GetSlotRect(i), false, dimFd,
				dimFd ? L"里" : nullptr, irr::video::SColor(225, 30, 41, 59), irr::video::SColor(200, 148, 163, 184));
		}
		if(hasOverflow) {
			bool dimFd = false;
			auto* underTex = resolveCardTex(vec[total - 1 - shown], dimFd);
			drawOverflowTile(underTex, m.GetSlotRect(maxSlots - 1), total - shown, hoveredIdx == maxSlots - 1, isOpp);
		}
		if(hoveredIdx >= 0 && hoveredIdx < shown) {
			bool dimFd = false;
			auto* tex = resolveCardTex(vec[total - 1 - hoveredIdx], dimFd);
			drawCardTile(tex, m.GetSlotRect(hoveredIdx), true, dimFd,
				dimFd ? L"里" : nullptr, irr::video::SColor(225, 30, 41, 59), irr::video::SColor(200, 148, 163, 184));
		}

		ZoneDrawRoundedBorder(driver, m.panel, L.panelRad, panelBorder);
	};

	drawPilePanel(1, L.extra, 1, L"表侧额外", LOCATION_EXTRA);
	drawPilePanel(2, L.banish, 2, L"除外", LOCATION_REMOVED);
	drawPilePanel(3, L.grave, 3, L"墓地", LOCATION_GRAVE);

	if(wCmdMenu && wCmdMenu->isVisible() && wCmdMenu->getAbsolutePosition().isRectCollided(L.infoBody))
		wCmdMenu->draw();
	if(stTip && stTip->isVisible() && stTip->getAbsolutePosition().isRectCollided(L.infoBody))
		stTip->draw();
}

void Game::DrawMiniControlAccents() {
	ZoneSummaryLayout L = GetZoneSummaryLayout();
	irr::s32 rad = std::max<irr::s32>(3, L.btnRad - 1);
	if(btnLeaveGame && btnLeaveGame->isVisible()) {
		ZoneDrawRoundedBorder(driver, btnLeaveGame->getAbsolutePosition(), rad, irr::video::SColor(215, 251, 90, 104));
	}
	if(wReplayControl && wReplayControl->isVisible() && btnReplayExit && btnReplayExit->isVisible()) {
		ZoneDrawRoundedBorder(driver, btnReplayExit->getAbsolutePosition(), rad, irr::video::SColor(215, 251, 90, 104));
	}
	if(btnCancelOrFinish && btnCancelOrFinish->isVisible()) {
		auto rc = btnCancelOrFinish->getAbsolutePosition();
		irr::gui::IGUIElement* blockers[] = {
			dField.panel, wCardSelect, wCardDisplay, wPosSelect,
			wANNumber, wANCard, wANAttribute, wANRace,
			wOptions, wQuery, wMessage, wACMessage, wSurrender,
			wCmdMenu, stTip
		};
		bool covered = false;
		for(auto* el : blockers) {
			if(el && el->isVisible() && el->getAbsolutePosition().isRectCollided(rc)) {
				covered = true;
				break;
			}
		}
		if(!covered) {
			irr::core::recti halo(rc.UpperLeftCorner.X - 1, rc.UpperLeftCorner.Y - 1,
				rc.LowerRightCorner.X + 1, rc.LowerRightCorner.Y + 1);
			ZoneDrawRoundedBorder(driver, halo, rad + 1, irr::video::SColor(95, 245, 196, 81));
			ZoneDrawRoundedFill(driver, rc, rad, irr::video::SColor(32, 245, 196, 81));
			ZoneDrawRoundedBorder(driver, rc, rad, irr::video::SColor(245, 245, 196, 81));
		}
	}
	irr::gui::IGUIButton* chainBtns[] = { btnChainIgnore, btnChainWhenAvail, btnChainAlways };
	for(auto* btn : chainBtns) {
		if(btn && btn->isVisible() && btn->isPressed()) {
			auto rc = btn->getAbsolutePosition();
			ZoneDrawRoundedFill(driver, rc, rad, irr::video::SColor(42, 56, 189, 248));
			ZoneDrawRoundedBorder(driver, rc, rad, irr::video::SColor(245, 56, 189, 248));
		}
	}
}
void Game::DrawZoneRevealDrawer() {
	if(!zone_reveal_drawer_open || !dInfo.isStarted || is_building)
		return;
	if(dInfo.isReplay || dInfo.player_type == 7 || zone_revealed_cards.empty())
		return;
	if((wBigCard && wBigCard->isVisible())
		|| (dField.panel && dField.panel->isVisible())
		|| (wCardSelect && wCardSelect->isVisible())
		|| (wCardDisplay && wCardDisplay->isVisible()))
		return;

	ZoneSummaryLayout L = GetZoneSummaryLayout();
	const auto& dr = L.revealDrawer;
	auto* hdrFont = titleFont ? titleFont : guiFont;
	auto* miniFont = zoneMiniFont ? zoneMiniFont : guiFont;
	auto* tagFont = miniFont;

	float sx = std::max(1u, window_size.Width) / 2560.0f;
	float sy = std::max(1u, window_size.Height) / 1440.0f;
	irr::s32 drHdrH = std::max<irr::s32>(26, static_cast<irr::s32>(52.0f * sy + 0.5f));
	irr::s32 drPad = std::max<irr::s32>(5, static_cast<irr::s32>(10.0f * sx + 0.5f));
	irr::s32 drRowH = std::max<irr::s32>(52, static_cast<irr::s32>(104.0f * sy + 0.5f));
	irr::s32 drRowGap = std::max<irr::s32>(4, static_cast<irr::s32>(8.0f * sy + 0.5f));
	irr::s32 drStep = drRowH + drRowGap;
	irr::s32 drSbW = std::max<irr::s32>(6, static_cast<irr::s32>(9.0f * sx + 0.5f));
	irr::s32 drCloseSz = std::max<irr::s32>(16, drHdrH - drPad * 2);
	irr::s32 drCy = dr.UpperLeftCorner.Y + drHdrH / 2;

	ZoneDrawRoundedFill(driver, dr, L.panelRad, irr::video::SColor(246, 15, 23, 38));

	// 标题栏
	irr::core::recti iconRc(dr.UpperLeftCorner.X + drPad, drCy - L.iconSize / 2,
		dr.UpperLeftCorner.X + drPad + L.iconSize, drCy + L.iconSize / 2);
	ZoneDrawHeaderIcon(driver, iconRc, 0, irr::video::SColor(255, 245, 208, 138));
	irr::core::recti drCloseRc(dr.LowerRightCorner.X - drPad - drCloseSz, drCy - drCloseSz / 2,
		dr.LowerRightCorner.X - drPad, drCy + drCloseSz / 2);
	irr::core::recti titleRc(iconRc.LowerRightCorner.X + std::max<irr::s32>(4, drPad * 3 / 5),
		dr.UpperLeftCorner.Y, drCloseRc.UpperLeftCorner.X - 6, dr.UpperLeftCorner.Y + drHdrH);

	int drTotal = static_cast<int>(zone_revealed_cards.size());
	wchar_t hdrBuf[64];
	myswprintf(hdrBuf, L"已展示历史 (%d)", drTotal);
	if(hdrFont)
		hdrFont->drawUstring(hdrBuf, titleRc, irr::video::SColor(255, 248, 250, 252), false, true, &titleRc);

	bool closeHover = (zone_reveal_drawer_hover == -2);
	ZoneDrawRoundedFill(driver, drCloseRc, std::max<irr::s32>(4, L.btnRad - 2),
		closeHover ? irr::video::SColor(225, 84, 31, 46) : irr::video::SColor(180, 28, 40, 62));
	ZoneDrawRoundedBorder(driver, drCloseRc, std::max<irr::s32>(4, L.btnRad - 2),
		closeHover ? irr::video::SColor(240, 251, 90, 104) : irr::video::SColor(145, 82, 104, 140));
	irr::video::SColor xCol = closeHover ? irr::video::SColor(255, 255, 236, 241) : irr::video::SColor(230, 198, 210, 226);
	ZoneDrawCloseCross(driver, drCloseRc, xCol);

	driver->draw2DRectangle(irr::video::SColor(68, 86, 112, 148),
		irr::core::recti(dr.UpperLeftCorner.X + drPad, dr.UpperLeftCorner.Y + drHdrH,
			dr.LowerRightCorner.X - drPad, dr.UpperLeftCorner.Y + drHdrH + 1));

	// 列表区（倒序：最新在最上）
	irr::core::recti drListRc(dr.UpperLeftCorner.X + drPad, dr.UpperLeftCorner.Y + drHdrH + drPad / 2,
		dr.LowerRightCorner.X - drPad - drSbW - 4, dr.LowerRightCorner.Y - drPad);
	irr::core::recti drTrackRc(dr.LowerRightCorner.X - drPad - drSbW, drListRc.UpperLeftCorner.Y,
		dr.LowerRightCorner.X - drPad, drListRc.LowerRightCorner.Y);

	irr::s32 viewH = std::max<irr::s32>(1, drListRc.getHeight());
	irr::s32 contentH = drTotal * drRowH + (drTotal - 1) * drRowGap;
	irr::s32 maxScroll = std::max<irr::s32>(0, contentH - viewH);
	zone_reveal_drawer_scroll = std::max<irr::s32>(0, std::min<irr::s32>(maxScroll, zone_reveal_drawer_scroll));

	auto drawClippedText = [&](irr::gui::CGUITTFont* fnt, const wchar_t* txt, const irr::core::recti& rc,
		irr::video::SColor col, bool hcenter, bool vcenter) {
		if(!fnt || !txt || !txt[0])
			return;
		irr::core::recti clip = rc;
		clip.clipAgainst(drListRc);
		if(clip.isValid() && clip.getWidth() > 0 && clip.getHeight() > 0)
			fnt->drawUstring(txt, rc, col, hcenter, vcenter, &clip);
	};

	irr::s32 rowPad = std::max<irr::s32>(4, static_cast<irr::s32>(8.0f * sy + 0.5f));
	irr::s32 rowRad = std::max<irr::s32>(4, L.btnRad - 1);
	irr::s32 thumbH = std::max<irr::s32>(24, drRowH - rowPad * 2);
	irr::s32 thumbW = std::max<irr::s32>(16, static_cast<irr::s32>(thumbH * 177.0f / 254.0f + 0.5f));
	irr::s32 gapX = std::max<irr::s32>(6, static_cast<irr::s32>(12.0f * sx + 0.5f));
	irr::s32 pillPadX = std::max<irr::s32>(5, static_cast<irr::s32>(10.0f * sx + 0.5f));
	irr::s32 pillGap = std::max<irr::s32>(4, static_cast<irr::s32>(7.0f * sx + 0.5f));

	for(int row = 0; row < drTotal; ++row) {
		irr::s32 rowY = drListRc.UpperLeftCorner.Y + row * drStep - zone_reveal_drawer_scroll;
		if(rowY + drRowH <= drListRc.UpperLeftCorner.Y)
			continue;
		if(rowY >= drListRc.LowerRightCorner.Y)
			break;

		const auto& item = zone_revealed_cards[drTotal - 1 - row];
		int seqNo = drTotal - row;
		bool hov = (zone_reveal_drawer_hover == row);
		bool isCurTurn = (dInfo.turn > 0 && item.turn == dInfo.turn);
		irr::core::recti rowRc(drListRc.UpperLeftCorner.X, rowY, drListRc.LowerRightCorner.X, rowY + drRowH);

		irr::video::SColor rowBg = hov
			? irr::video::SColor(242, 30, 48, 76)
			: (isCurTurn ? irr::video::SColor(226, 24, 36, 58) : irr::video::SColor(198, 19, 28, 45));
		irr::video::SColor rowBd = hov
			? irr::video::SColor(245, 245, 208, 138)
			: (isCurTurn ? irr::video::SColor(165, 96, 122, 158) : irr::video::SColor(110, 66, 86, 118));
		ZoneDrawRoundedFill(driver, rowRc, rowRad, rowBg, &drListRc);

		irr::core::recti thumbRc(rowRc.UpperLeftCorner.X + rowPad, rowY + rowPad,
			rowRc.UpperLeftCorner.X + rowPad + thumbW, rowY + rowPad + thumbH);
		if(auto* tex = imageManager.GetTexture(item.code, true)) {
			Draw2DImageFiltered(driver, tex, thumbRc, &drListRc, true);
		} else {
			driver->draw2DRectangle(irr::video::SColor(220, 26, 38, 58), thumbRc, &drListRc);
		}
		if(!hov && !isCurTurn)
			driver->draw2DRectangle(irr::video::SColor(48, 8, 13, 24), thumbRc, &drListRc);
		ZoneDrawRoundedBorder(driver, thumbRc, 0, irr::video::SColor(180, 12, 18, 30), &drListRc);

		irr::s32 textL = thumbRc.LowerRightCorner.X + gapX;
		irr::s32 textR = rowRc.LowerRightCorner.X - rowPad;
		irr::s32 midY = rowY + drRowH * 52 / 100;
		irr::core::recti nameRc(textL, rowY + rowPad, textR, midY);
		drawClippedText(guiFont ? guiFont : hdrFont, dataManager.GetName(item.code), nameRc,
			(hov || isCurTurn) ? irr::video::SColor(255, 244, 248, 252) : irr::video::SColor(220, 190, 202, 218),
			false, true);

		// 下排：回合号胶囊 + 来源胶囊 + 序号
		irr::s32 curX = textL;
		irr::s32 botCy = (midY + rowRc.LowerRightCorner.Y - rowPad) / 2;
		auto drawInlinePill = [&](const wchar_t* text, irr::video::SColor bg, irr::video::SColor bd, irr::video::SColor fg) {
			if(!text || !text[0] || !tagFont)
				return;
			auto d = tagFont->getDimension(text);
			irr::s32 pw = static_cast<irr::s32>(d.Width) + pillPadX;
			irr::s32 maxPh = std::max<irr::s32>(14, (rowRc.LowerRightCorner.Y - rowPad - midY) - 2);
			irr::s32 ph = std::max<irr::s32>(14, std::min<irr::s32>(maxPh, static_cast<irr::s32>(d.Height) * 92 / 100 + 2));
			if(curX + pw > textR)
				return;
			irr::core::recti pr(curX, botCy - ph / 2, curX + pw, botCy + ph / 2);
			ZoneDrawRoundedFill(driver, pr, 4, bg, &drListRc);
			ZoneDrawRoundedBorder(driver, pr, 4, bd, &drListRc);
			drawClippedText(tagFont, text, pr, fg, true, true);
			curX += pw + pillGap;
		};
		if(item.turn > 0) {
			wchar_t turnBuf[16];
			myswprintf(turnBuf, L"T%d", item.turn);
			drawInlinePill(turnBuf,
				isCurTurn ? irr::video::SColor(238, 22, 36, 58) : irr::video::SColor(205, 14, 21, 34),
				isCurTurn ? irr::video::SColor(240, 245, 208, 138) : irr::video::SColor(135, 88, 104, 130),
				isCurTurn ? irr::video::SColor(255, 255, 250, 232) : irr::video::SColor(210, 156, 170, 192));
		}
		const wchar_t* srcTag = (item.tag == 1) ? L"展示" : (item.tag == 2 ? L"回收" : L"检索");
		drawInlinePill(srcTag,
			(item.tag == 1) ? irr::video::SColor(232, 122, 72, 14) : (item.tag == 2 ? irr::video::SColor(232, 14, 98, 90) : irr::video::SColor(232, 12, 86, 118)),
			(item.tag == 1) ? irr::video::SColor(220, 245, 200, 96) : (item.tag == 2 ? irr::video::SColor(220, 94, 214, 198) : irr::video::SColor(220, 56, 189, 248)),
			(item.tag == 1) ? irr::video::SColor(255, 255, 246, 214) : (item.tag == 2 ? irr::video::SColor(255, 226, 252, 248) : irr::video::SColor(255, 232, 248, 255)));

		if(tagFont && curX + 16 < textR) {
			wchar_t seqBuf[16];
			myswprintf(seqBuf, L"#%d", seqNo);
			irr::s32 sw = static_cast<irr::s32>(tagFont->getDimension(seqBuf).Width) + 2;
			irr::core::recti seqRc(std::max<irr::s32>(curX, textR - sw), midY, textR, rowRc.LowerRightCorner.Y - rowPad);
			drawClippedText(tagFont, seqBuf, seqRc, irr::video::SColor(165, 138, 154, 180), false, true);
		}
		ZoneDrawRoundedBorder(driver, rowRc, rowRad, rowBd, &drListRc);
	}

	if(maxScroll > 0) {
		irr::s32 trackRad = std::max<irr::s32>(2, drSbW / 2);
		ZoneDrawRoundedFill(driver, drTrackRc, trackRad, irr::video::SColor(130, 26, 39, 60));
		irr::s32 trackH = std::max<irr::s32>(1, drTrackRc.getHeight());
		irr::s32 sbThumbH = std::max<irr::s32>(20, trackH * viewH / std::max<irr::s32>(1, contentH));
		irr::s32 travel = std::max<irr::s32>(0, trackH - sbThumbH);
		irr::s32 sbThumbY = drTrackRc.UpperLeftCorner.Y + (travel > 0
			? static_cast<irr::s32>(static_cast<long long>(travel) * zone_reveal_drawer_scroll / maxScroll) : 0);
		irr::core::recti drThumbRc(drTrackRc.UpperLeftCorner.X, sbThumbY, drTrackRc.LowerRightCorner.X, sbThumbY + sbThumbH);
		ZoneDrawRoundedFill(driver, drThumbRc, trackRad,
			zone_reveal_drawer_dragging ? irr::video::SColor(238, 245, 208, 138) : irr::video::SColor(195, 120, 146, 182));
	}

	ZoneDrawRoundedBorder(driver, dr, L.panelRad, irr::video::SColor(205, 184, 148, 86));
}

void Game::DrawCardGrid() {
	if(!gameConf.modern_ui || !dInfo.isStarted || is_building)
		return;
	if(wBigCard && wBigCard->isVisible())
		return;

	const bool selVis = (wCardSelect && wCardSelect->isVisible());
	const bool dispVis = (wCardDisplay && wCardDisplay->isVisible());
	if(!selVis && !dispVis)
		return;

	int drawOrder[2] = { -1, -1 };
	int drawCount = 0;
	if(selVis && dispVis) {
		// 先画底层，后画顶层
		if(card_grid[1].openSeq >= card_grid[0].openSeq) {
			drawOrder[0] = 0; drawOrder[1] = 1;
		} else {
			drawOrder[0] = 1; drawOrder[1] = 0;
		}
		drawCount = 2;
	} else if(selVis) {
		drawOrder[0] = 0; drawCount = 1;
	} else {
		drawOrder[0] = 1; drawCount = 1;
	}

	auto isWindowFading = [&](irr::gui::IGUIWindow* win) -> bool {
		for(const auto& fu : fadingList) {
			if(fu.guiFading == win && fu.fadingFrame > 0)
				return true;
		}
		return false;
	};

	auto* hdrFont = titleFont ? titleFont : guiFont;
	auto* miniFont = zoneMiniFont ? zoneMiniFont : guiFont;
	auto* tagFont = miniFont;
	const float uiScale = std::min(xScale, yScale);

	for(int idx = 0; idx < drawCount; ++idx) {
		const int which = drawOrder[idx];
		irr::gui::IGUIWindow* win = (which == 0) ? wCardSelect : wCardDisplay;
		if(!win || !win->isVisible())
			continue;

		const auto& cards = (which == 0) ? dField.selectable_cards : dField.display_cards;
		irr::gui::IGUIButton* okBtn = (which == 0) ? btnSelectOK : btnDisplayOK;
		const bool okVisible = (okBtn && okBtn->isVisible());
		const bool isActionMsg = (dInfo.curMsg == MSG_SELECT_CARD || dInfo.curMsg == MSG_SELECT_UNSELECT_CARD
			|| dInfo.curMsg == MSG_SELECT_SUM || dInfo.curMsg == MSG_SORT_CARD);
		const bool isCmdSelect = ((dInfo.curMsg == MSG_SELECT_IDLECMD || dInfo.curMsg == MSG_SELECT_BATTLECMD
			|| dInfo.curMsg == MSG_SELECT_CHAIN) && dField.list_command != COMMAND_LIST);
		const bool isInteractiveSelect = (which == 0) && !dInfo.isReplay && (dInfo.player_type != 7) && (isActionMsg || isCmdSelect);
		const bool showCloseBtn = !isInteractiveSelect && okVisible;

		CardGridLayout L = BuildCardGridLayout(which);
		auto& st = card_grid[which];
		st.scrollY = std::max<irr::s32>(0, std::min<irr::s32>(L.maxScroll, st.scrollY));

		// 外阴影 + 主体圆角底板
		const irr::core::recti& wr = L.winRect;
		if(wr.getWidth() < 8 || wr.getHeight() < 8)
			continue;
		ZoneDrawSoftShadow(driver, wr, L.panelRad);
		ZoneDrawRoundedFill(driver, wr, L.panelRad, irr::video::SColor(246, 15, 22, 36));

		irr::video::SColor frameBorder = irr::video::SColor(188, 92, 116, 154);
		if(L.singleSide == 0)
			frameBorder = irr::video::SColor(195, 56, 160, 224);
		else if(L.singleSide == 1)
			frameBorder = irr::video::SColor(195, 251, 90, 104);

		// 展开/收起动画中只画简洁外壳，避免内容拉伸
		if(isWindowFading(win)) {
			ZoneDrawRoundedBorder(driver, wr, L.panelRad, frameBorder);
			continue;
		}

		// 标题栏底色 + 顶部阵营强调条 + 分割线
		ZoneDrawRoundedFill(driver, L.headerRect, L.panelRad, irr::video::SColor(250, 21, 31, 50), nullptr, true, false);

		const irr::s32 accentInset = std::max<irr::s32>(4, L.panelRad - 1);
		const irr::s32 accentH = std::max<irr::s32>(2, static_cast<irr::s32>(2.5f * uiScale + 0.5f));
		if(wr.getWidth() > accentInset * 2 + 4) {
			if(L.splitBySide) {
				irr::s32 midX = (wr.UpperLeftCorner.X + wr.LowerRightCorner.X) / 2;
				driver->draw2DRectangle(irr::video::SColor(232, 56, 189, 248),
					irr::core::recti(wr.UpperLeftCorner.X + accentInset, wr.UpperLeftCorner.Y + 1, midX, wr.UpperLeftCorner.Y + 1 + accentH));
				driver->draw2DRectangle(irr::video::SColor(232, 251, 90, 104),
					irr::core::recti(midX, wr.UpperLeftCorner.Y + 1, wr.LowerRightCorner.X - accentInset, wr.UpperLeftCorner.Y + 1 + accentH));
			} else {
				irr::video::SColor accentCol = (L.singleSide == 0) ? irr::video::SColor(235, 56, 189, 248)
					: ((L.singleSide == 1) ? irr::video::SColor(235, 251, 90, 104) : irr::video::SColor(185, 148, 163, 184));
				driver->draw2DRectangle(accentCol,
					irr::core::recti(wr.UpperLeftCorner.X + accentInset, wr.UpperLeftCorner.Y + 1,
						wr.LowerRightCorner.X - accentInset, wr.UpperLeftCorner.Y + 1 + accentH));
			}
		}
		driver->draw2DRectangle(irr::video::SColor(84, 86, 112, 148),
			irr::core::recti(wr.UpperLeftCorner.X + 1, L.headerRect.LowerRightCorner.Y,
				wr.LowerRightCorner.X - 1, L.headerRect.LowerRightCorner.Y + 1));

		// 标题栏左侧：阵营徽章（单一阵营时） + 标题文字（扣除顶部强调条后垂直居中）
		irr::s32 titleLeft = wr.UpperLeftCorner.X + L.padX;
		irr::s32 titleRight = wr.LowerRightCorner.X - L.padX;
		const irr::s32 hdrContentTop = L.headerRect.UpperLeftCorner.Y + accentH + 1;
		const irr::s32 hCy = (hdrContentTop + L.headerRect.LowerRightCorner.Y) / 2;

		if(L.singleSide == 0 || L.singleSide == 1) {
			const bool oppCamp = (L.singleSide == 1);
			const wchar_t* campTxt = oppCamp ? L"对手" : L"我方";
			auto* pillFont = guiFont ? guiFont : miniFont;
			irr::s32 pw = pillFont ? (static_cast<irr::s32>(pillFont->getDimension(campTxt).Width) + std::max<irr::s32>(14, L.padX)) : static_cast<irr::s32>(46 * uiScale);
			irr::s32 ph = std::max<irr::s32>(20, L.headerH - L.padY * 2 + 4);
			irr::core::recti campRc(titleLeft, hCy - ph / 2, titleLeft + pw, hCy + ph / 2);
			ZoneDrawRoundedFill(driver, campRc, 5, oppCamp ? irr::video::SColor(242, 84, 31, 46) : irr::video::SColor(242, 20, 76, 124));
			ZoneDrawRoundedBorder(driver, campRc, 5, oppCamp ? irr::video::SColor(245, 251, 90, 104) : irr::video::SColor(245, 56, 189, 248));
			if(pillFont)
				pillFont->drawUstring(campTxt, campRc, oppCamp ? irr::video::SColor(255, 255, 236, 241) : irr::video::SColor(255, 240, 249, 255), true, true, &campRc);
			titleLeft = campRc.LowerRightCorner.X + std::max<irr::s32>(6, L.gapX);
		}

		// 标题栏右侧：关闭按钮(查看模式) 或 选卡进度胶囊
		if(showCloseBtn) {
			const bool closeHover = (st.hoverItem == -3);
			const irr::s32 cRad = std::min<irr::s32>(8, std::max<irr::s32>(4, static_cast<irr::s32>(5.0f * uiScale + 0.5f)));
			ZoneDrawRoundedFill(driver, L.closeBtnRect, cRad,
				closeHover ? irr::video::SColor(230, 84, 31, 46) : irr::video::SColor(180, 28, 40, 62));
			ZoneDrawRoundedBorder(driver, L.closeBtnRect, cRad,
				closeHover ? irr::video::SColor(245, 251, 90, 104) : irr::video::SColor(145, 82, 104, 140));
			const irr::video::SColor xCol = closeHover ? irr::video::SColor(255, 255, 236, 241) : irr::video::SColor(230, 198, 210, 226);
			ZoneDrawCloseCross(driver, L.closeBtnRect, xCol);
			titleRight = L.closeBtnRect.UpperLeftCorner.X - std::max<irr::s32>(6, L.gapX);
		} else if(isInteractiveSelect) {
			wchar_t progBuf[64] = L"";
			bool progReady = false;
			if(dInfo.curMsg == MSG_SELECT_CARD && dField.select_max > 0) {
				int sel = static_cast<int>(dField.selected_cards.size());
				if(dField.select_min == dField.select_max)
					myswprintf(progBuf, L"已选 %d/%d", sel, dField.select_max);
				else
					myswprintf(progBuf, L"已选 %d/%d-%d", sel, dField.select_min, dField.select_max);
				progReady = dField.select_ready;
			} else if(dInfo.curMsg == MSG_SELECT_UNSELECT_CARD && dField.select_max > 0) {
				int sel = 0;
				for(auto* c : dField.selectable_cards)
					if(c && c->is_selected) ++sel;
				if(st.pendingUnselectOrigIndex >= 0)
					++sel;
				if(dField.select_min == dField.select_max)
					myswprintf(progBuf, L"已选 %d/%d", sel, dField.select_max);
				else
					myswprintf(progBuf, L"已选 %d/%d-%d", sel, dField.select_min, dField.select_max);
				progReady = dField.select_ready || (st.pendingUnselectOrigIndex >= 0);
			} else if(dInfo.curMsg == MSG_SORT_CARD && dField.select_max > 0) {
				myswprintf(progBuf, L"已排 %d/%d", dField.select_min, dField.select_max);
				progReady = (dField.select_min == dField.select_max);
			}
			auto* progFont = guiFont ? guiFont : miniFont;
			if(progBuf[0] && progFont) {
				irr::s32 pw = static_cast<irr::s32>(progFont->getDimension(progBuf).Width) + std::max<irr::s32>(14, L.padX);
				irr::s32 ph = std::max<irr::s32>(20, L.headerH - L.padY * 2 + 4);
				irr::core::recti pRc(titleRight - pw, hCy - ph / 2, titleRight, hCy + ph / 2);
				ZoneDrawRoundedFill(driver, pRc, 5, progReady ? irr::video::SColor(242, 20, 76, 124) : irr::video::SColor(225, 24, 40, 66));
				ZoneDrawRoundedBorder(driver, pRc, 5, progReady ? irr::video::SColor(245, 56, 189, 248) : irr::video::SColor(185, 86, 122, 168));
				progFont->drawUstring(progBuf, pRc, progReady ? irr::video::SColor(255, 240, 249, 255) : irr::video::SColor(245, 216, 230, 246), true, true, &pRc);
				titleRight = pRc.UpperLeftCorner.X - std::max<irr::s32>(6, L.gapX);
			}
		}

		if(hdrFont && titleRight > titleLeft + 10) {
			const wchar_t* title = win->getText();
			if(title && title[0]) {
				irr::core::recti titleRc(titleLeft, hdrContentTop, titleRight, L.headerRect.LowerRightCorner.Y);
				hdrFont->drawUstring(title, titleRc, irr::video::SColor(255, 244, 248, 252), false, true, &titleRc);
			}
		}

		// 视口内绘制：分区标题 + 卡片网格
		const irr::core::vector2di viewOrg(L.viewRect.UpperLeftCorner.X, L.viewRect.UpperLeftCorner.Y - st.scrollY);
		auto drawClippedText = [&](irr::gui::CGUITTFont* fnt, const wchar_t* txt, const irr::core::recti& rc,
			irr::video::SColor col, bool hcenter, bool vcenter) {
			if(!fnt || !txt || !txt[0])
				return;
			irr::core::recti clip = rc;
			clip.clipAgainst(L.viewRect);
			if(clip.isValid() && clip.getWidth() > 0 && clip.getHeight() > 0)
				fnt->drawUstring(txt, rc, col, hcenter, vcenter, &clip);
		};

		// 分区标题（敌我混选时）
		for(const auto& sec : L.sections) {
			irr::core::recti shRc = sec.headerRect + viewOrg;
			if(shRc.LowerRightCorner.Y <= L.viewRect.UpperLeftCorner.Y || shRc.UpperLeftCorner.Y >= L.viewRect.LowerRightCorner.Y)
				continue;
			const wchar_t* sideTxt = sec.isOpp ? L"对手" : L"我方";
			auto* sFont = guiFont ? guiFont : miniFont;
			irr::s32 pillW = sFont ? (static_cast<irr::s32>(sFont->getDimension(sideTxt).Width) + std::max<irr::s32>(14, L.padX)) : static_cast<irr::s32>(44 * uiScale);
			irr::s32 pillH = std::max<irr::s32>(16, shRc.getHeight() - 2);
			irr::s32 cy = (shRc.UpperLeftCorner.Y + shRc.LowerRightCorner.Y) / 2;
			irr::core::recti pillRc(shRc.UpperLeftCorner.X, cy - pillH / 2, shRc.UpperLeftCorner.X + pillW, cy + pillH / 2);
			ZoneDrawRoundedFill(driver, pillRc, 4,
				sec.isOpp ? irr::video::SColor(242, 84, 31, 46) : irr::video::SColor(242, 20, 76, 124), &L.viewRect);
			ZoneDrawRoundedBorder(driver, pillRc, 4,
				sec.isOpp ? irr::video::SColor(245, 251, 90, 104) : irr::video::SColor(245, 56, 189, 248), &L.viewRect);
			drawClippedText(sFont, sideTxt, pillRc,
				sec.isOpp ? irr::video::SColor(255, 255, 236, 241) : irr::video::SColor(255, 240, 249, 255), true, true);

			wchar_t cntBuf[32];
			myswprintf(cntBuf, L"%d张", sec.count);
			irr::s32 cntW = sFont ? (static_cast<irr::s32>(sFont->getDimension(cntBuf).Width) + 8) : 32;
			irr::core::recti cntRc(pillRc.LowerRightCorner.X + 6, shRc.UpperLeftCorner.Y, pillRc.LowerRightCorner.X + 6 + cntW, shRc.LowerRightCorner.Y);
			drawClippedText(sFont, cntBuf, cntRc,
				sec.isOpp ? irr::video::SColor(240, 255, 224, 229) : irr::video::SColor(240, 147, 214, 248), false, true);

			irr::s32 lineX = cntRc.LowerRightCorner.X + 6;
			if(lineX < shRc.LowerRightCorner.X - 4) {
				irr::core::recti lineRc(lineX, cy, shRc.LowerRightCorner.X, cy + 1);
				lineRc.clipAgainst(L.viewRect);
				if(lineRc.isValid() && lineRc.getWidth() > 0 && lineRc.getHeight() > 0)
					driver->draw2DRectangle(sec.isOpp ? irr::video::SColor(125, 251, 90, 104) : irr::video::SColor(125, 56, 189, 248), lineRc);
			}
		}

		// 绘制每张卡片
		int hoveredItemIdx = -1;
		irr::core::recti hoveredCardScreenRc;
		for(int i = 0; i < static_cast<int>(L.items.size()); ++i) {
			const auto& item = L.items[i];
			if(item.origIndex < 0 || item.origIndex >= static_cast<int>(cards.size()))
				continue;
			ClientCard* pcard = cards[item.origIndex];
			if(!pcard)
				continue;

			irr::core::recti cellRc = item.cellRect + viewOrg;
			if(cellRc.LowerRightCorner.Y <= L.viewRect.UpperLeftCorner.Y || cellRc.UpperLeftCorner.Y >= L.viewRect.LowerRightCorner.Y)
				continue;

			irr::core::recti labelRc = item.labelRect + viewOrg;
			irr::core::recti cardRc = item.cardRect + viewOrg;

			const bool isCont = (which == 0 && dField.select_continuous);
			const bool isOpp = (pcard->location == LOCATION_OVERLAY && pcard->overlayTarget)
				? (pcard->overlayTarget->controler != 0) : (pcard->controler != 0);
			const bool isHovered = (st.hoverItem == i);
			if(isHovered) {
				hoveredItemIdx = i;
				hoveredCardScreenRc = cardRc;
			}

			int badgeOrder = 0;
			bool isSelected = false;
			if(isInteractiveSelect) {
				if(dInfo.curMsg == MSG_SORT_CARD) {
					if(item.origIndex < static_cast<int>(dField.sort_list.size()) && dField.sort_list[item.origIndex] > 0) {
						isSelected = true;
						badgeOrder = dField.sort_list[item.origIndex];
					}
				} else if(dInfo.curMsg == MSG_SELECT_UNSELECT_CARD && st.pendingUnselectOrigIndex == item.origIndex) {
					isSelected = true;
				} else if(pcard->is_selected) {
					isSelected = true;
					if(dInfo.curMsg == MSG_SELECT_CARD && dField.select_max > 1) {
						for(size_t si = 0; si < dField.selected_cards.size(); ++si) {
							if(dField.selected_cards[si] == pcard) {
								badgeOrder = static_cast<int>(si + 1);
								break;
							}
						}
					}
				}
			}

			const bool isDeckOrExtra = (pcard->location == LOCATION_DECK || pcard->location == LOCATION_EXTRA);
			const bool isFaceupDeckOrExtra = isDeckOrExtra && ((pcard->position & POS_FACEDOWN) == 0) && (pcard->code != 0);
			const bool isDimFacedown = (!isDeckOrExtra) && ((pcard->position & POS_FACEDOWN) != 0)
				&& (pcard->location == LOCATION_REMOVED || pcard->location == LOCATION_MZONE || pcard->location == LOCATION_SZONE)
				&& (pcard->code != 0);
			const bool isStolenOverlay = (pcard->location == LOCATION_OVERLAY && pcard->overlayTarget && pcard->owner != pcard->overlayTarget->controler);

			// 1) 顶部位置标签（保留敌我阵营色，不被选中态覆盖）
			wchar_t locBuf[128] = L"";
			if(isCont) {
				myswprintf(locBuf, L"%ls", dataManager.unknown_string);
			} else if(which == 0 && dField.cant_check_grave && pcard->location == LOCATION_GRAVE) {
				myswprintf(locBuf, L"%ls", dataManager.FormatLocation(pcard->location, 0));
			} else if(pcard->location == 0) {
				locBuf[0] = 0;
			} else if(pcard->location == LOCATION_OVERLAY && pcard->overlayTarget) {
				myswprintf(locBuf, L"%ls[%d](%d)",
					dataManager.FormatLocation(pcard->overlayTarget), pcard->overlayTarget->sequence + 1, pcard->sequence + 1);
			} else {
				myswprintf(locBuf, L"%ls[%d]", dataManager.FormatLocation(pcard), pcard->sequence + 1);
			}

			irr::video::SColor lblBg = isCont ? irr::video::SColor(230, 32, 44, 66)
				: (isOpp ? irr::video::SColor(236, 50, 22, 32) : irr::video::SColor(236, 20, 62, 102));
			irr::video::SColor lblBd = isSelected ? irr::video::SColor(255, 250, 204, 21)
				: (isCont ? irr::video::SColor(160, 96, 120, 156)
					: (isOpp ? irr::video::SColor(185, 251, 90, 104) : irr::video::SColor(185, 56, 168, 232)));
			irr::video::SColor lblFg = isStolenOverlay ? irr::video::SColor(255, 253, 224, 128)
				: (isOpp ? irr::video::SColor(255, 255, 236, 241) : irr::video::SColor(255, 234, 246, 255));

			ZoneDrawRoundedFill(driver, labelRc, 3, lblBg, &L.viewRect);
			if(!isCont) {
				irr::core::recti barRc(labelRc.UpperLeftCorner.X + 1, labelRc.UpperLeftCorner.Y + 2,
					labelRc.UpperLeftCorner.X + 4, labelRc.LowerRightCorner.Y - 2);
				barRc.clipAgainst(L.viewRect);
				if(barRc.isValid() && barRc.getWidth() > 0 && barRc.getHeight() > 0)
					driver->draw2DRectangle(isOpp ? irr::video::SColor(250, 251, 90, 104) : irr::video::SColor(250, 56, 189, 248), barRc);
			}
			ZoneDrawRoundedBorder(driver, labelRc, 3, lblBd, &L.viewRect);
			drawClippedText(tagFont, locBuf, labelRc, lblFg, true, true);

			// 2) 卡图渲染（决斗中复用高清 fit 贴图 + GPU 三线性过滤）
			irr::video::ITexture* tex = nullptr;
			if(pcard->code) {
				tex = imageManager.GetTexture(pcard->code, true);
				if(!tex) tex = imageManager.tUnknownFit ? imageManager.tUnknownFit : imageManager.tUnknown;
			} else if(isCont && pcard->chain_code) {
				tex = imageManager.GetTexture(pcard->chain_code, true);
				if(!tex) tex = imageManager.tUnknownFit ? imageManager.tUnknownFit : imageManager.tUnknown;
			} else {
				const int coverIdx = pcard->controler ? 1 : 0;
				tex = imageManager.tCover[coverIdx] ? imageManager.tCover[coverIdx] : imageManager.tButtonFacedown[coverIdx];
			}

			if(tex) {
				Draw2DImageFiltered(driver, tex, cardRc, &L.viewRect, true);
			} else {
				irr::core::recti fillRc = cardRc;
				fillRc.clipAgainst(L.viewRect);
				if(fillRc.isValid() && fillRc.getWidth() > 0 && fillRc.getHeight() > 0)
					driver->draw2DRectangle(irr::video::SColor(225, 26, 38, 58), fillRc);
			}

			// 表侧卡组/表侧额外添加“表侧”角标；非卡组/额外的里侧卡（如里侧除外/盖卡）暗化并加“里”角标
			if(isFaceupDeckOrExtra) {
				if(tagFont) {
					auto td = tagFont->getDimension(L"表侧");
					irr::s32 tw = std::max<irr::s32>(26, static_cast<irr::s32>(td.Width) + 8);
					irr::s32 th = std::max<irr::s32>(14, static_cast<irr::s32>(td.Height) + 2);
					irr::core::recti fuRc(cardRc.LowerRightCorner.X - tw - 3, cardRc.LowerRightCorner.Y - th - 3,
						cardRc.LowerRightCorner.X - 3, cardRc.LowerRightCorner.Y - 3);
					ZoneDrawRoundedFill(driver, fuRc, 3, irr::video::SColor(236, 14, 78, 108), &L.viewRect);
					ZoneDrawRoundedBorder(driver, fuRc, 3, irr::video::SColor(235, 56, 189, 248), &L.viewRect);
					drawClippedText(tagFont, L"表侧", fuRc, irr::video::SColor(255, 232, 248, 255), true, true);
				}
			} else if(isDimFacedown) {
				irr::core::recti dimRc = cardRc;
				dimRc.clipAgainst(L.viewRect);
				if(dimRc.isValid() && dimRc.getWidth() > 0 && dimRc.getHeight() > 0)
					driver->draw2DRectangle(irr::video::SColor(95, 8, 12, 22), dimRc);
				if(tagFont) {
					auto td = tagFont->getDimension(L"里");
					irr::s32 tw = std::max<irr::s32>(16, static_cast<irr::s32>(td.Width) + 8);
					irr::s32 th = std::max<irr::s32>(14, static_cast<irr::s32>(td.Height) + 2);
					irr::core::recti fdRc(cardRc.LowerRightCorner.X - tw - 3, cardRc.LowerRightCorner.Y - th - 3,
						cardRc.LowerRightCorner.X - 3, cardRc.LowerRightCorner.Y - 3);
					ZoneDrawRoundedFill(driver, fdRc, 3, irr::video::SColor(232, 22, 32, 50), &L.viewRect);
					ZoneDrawRoundedBorder(driver, fdRc, 3, irr::video::SColor(215, 148, 163, 184), &L.viewRect);
					drawClippedText(tagFont, L"里", fdRc, irr::video::SColor(255, 226, 232, 240), true, true);
				}
			}

			// 3) 选中态（亮金发光框，多选/排序时额外显示序号）与悬停态
			if(isSelected) {
				irr::core::recti tintRc = cardRc;
				tintRc.clipAgainst(L.viewRect);
				if(tintRc.isValid() && tintRc.getWidth() > 0 && tintRc.getHeight() > 0)
					driver->draw2DRectangle(irr::video::SColor(34, 250, 204, 21), tintRc);
				irr::core::recti halo(cardRc.UpperLeftCorner.X - 2, cardRc.UpperLeftCorner.Y - 2,
					cardRc.LowerRightCorner.X + 2, cardRc.LowerRightCorner.Y + 2);
				irr::core::recti rim1(cardRc.UpperLeftCorner.X - 1, cardRc.UpperLeftCorner.Y - 1,
					cardRc.LowerRightCorner.X + 1, cardRc.LowerRightCorner.Y + 1);
				ZoneDrawRoundedBorder(driver, halo, 3, irr::video::SColor(150, 250, 204, 21), &L.viewRect);
				ZoneDrawRoundedBorder(driver, rim1, 2, irr::video::SColor(255, 254, 224, 92), &L.viewRect);
				ZoneDrawRoundedBorder(driver, cardRc, 1, irr::video::SColor(255, 254, 224, 92), &L.viewRect);

				if(badgeOrder > 0 && miniFont) {
					irr::s32 bSz = std::max<irr::s32>(18, static_cast<irr::s32>(20.0f * uiScale + 0.5f));
					irr::core::recti bRc(cardRc.LowerRightCorner.X - bSz - 3, cardRc.UpperLeftCorner.Y + 3,
						cardRc.LowerRightCorner.X - 3, cardRc.UpperLeftCorner.Y + 3 + bSz);
					irr::core::recti bClip = bRc;
					bClip.clipAgainst(L.viewRect);
					if(bClip.isValid() && bClip.getWidth() > 0 && bClip.getHeight() > 0) {
						ZoneDrawRoundedFill(driver, bRc, 4, irr::video::SColor(248, 245, 196, 36), &L.viewRect);
						ZoneDrawRoundedBorder(driver, bRc, 4, irr::video::SColor(255, 255, 250, 220), &L.viewRect);
						wchar_t ordBuf[16];
						myswprintf(ordBuf, L"%d", badgeOrder);
						drawClippedText(miniFont, ordBuf, bRc, irr::video::SColor(255, 15, 23, 42), true, true);
					}
				}
			} else if(isHovered) {
				irr::core::recti tintRc = cardRc;
				tintRc.clipAgainst(L.viewRect);
				if(tintRc.isValid() && tintRc.getWidth() > 0 && tintRc.getHeight() > 0)
					driver->draw2DRectangle(irr::video::SColor(24, 255, 255, 255), tintRc);
				irr::core::recti halo(cardRc.UpperLeftCorner.X - 2, cardRc.UpperLeftCorner.Y - 2,
					cardRc.LowerRightCorner.X + 2, cardRc.LowerRightCorner.Y + 2);
				irr::core::recti rim(cardRc.UpperLeftCorner.X - 1, cardRc.UpperLeftCorner.Y - 1,
					cardRc.LowerRightCorner.X + 1, cardRc.LowerRightCorner.Y + 1);
				ZoneDrawRoundedBorder(driver, halo, 3, irr::video::SColor(130, 250, 216, 89), &L.viewRect);
				ZoneDrawRoundedBorder(driver, rim, 2, irr::video::SColor(255, 254, 232, 118), &L.viewRect);
			} else {
				irr::video::SColor cardBd = isCont ? irr::video::SColor(155, 86, 108, 142)
					: (isOpp ? irr::video::SColor(165, 251, 90, 104) : irr::video::SColor(165, 56, 168, 232));
				ZoneDrawRoundedBorder(driver, cardRc, 1, cardBd, &L.viewRect);
			}
		}

		// 右侧细竖滚动条（超出 3 行时）
		if(L.maxScroll > 0) {
			const irr::s32 trRad = std::max<irr::s32>(2, L.sbW / 2);
			ZoneDrawRoundedFill(driver, L.sbTrackRect, trRad, irr::video::SColor(135, 26, 39, 60));
			ZoneDrawRoundedFill(driver, L.sbThumbRect, trRad,
				st.draggingSb ? irr::video::SColor(242, 245, 208, 138) : irr::video::SColor(200, 120, 146, 182));
		}

		// 底栏：分割线 + 确定按钮或状态提示
		driver->draw2DRectangle(irr::video::SColor(70, 86, 112, 148),
			irr::core::recti(wr.UpperLeftCorner.X + L.padX, L.footerRect.UpperLeftCorner.Y,
				wr.LowerRightCorner.X - L.padX, L.footerRect.UpperLeftCorner.Y + 1));

		if(okVisible) {
			const bool okHover = (st.hoverItem == -2);
			const bool unselectConfirm = (dInfo.curMsg == MSG_SELECT_UNSELECT_CARD) && (st.pendingUnselectOrigIndex >= 0 || dField.select_ready);
			const bool unselectCancelOnly = (dInfo.curMsg == MSG_SELECT_UNSELECT_CARD) && !unselectConfirm && dField.select_cancelable;
			const bool sortReady = (dInfo.curMsg == MSG_SORT_CARD) && (dField.select_min == dField.select_max);
			const bool cyanPrimary = isInteractiveSelect && (
				((dInfo.curMsg == MSG_SELECT_CARD || dInfo.curMsg == MSG_SELECT_SUM) && dField.select_ready)
				|| sortReady
				|| unselectConfirm);
			const irr::s32 btnRad = std::min<irr::s32>(10, std::max<irr::s32>(5, static_cast<irr::s32>(6.0f * uiScale + 0.5f)));
			irr::video::SColor btnBg = cyanPrimary
				? (okHover ? irr::video::SColor(252, 34, 110, 178) : irr::video::SColor(246, 24, 84, 140))
				: (okHover ? irr::video::SColor(244, 34, 72, 114) : irr::video::SColor(235, 28, 44, 70));
			irr::video::SColor btnBd = cyanPrimary
				? (okHover ? irr::video::SColor(255, 186, 230, 253) : irr::video::SColor(235, 56, 189, 248))
				: (okHover ? irr::video::SColor(248, 125, 211, 252) : irr::video::SColor(190, 86, 116, 156));
			irr::video::SColor btnFg = irr::video::SColor(255, 240, 249, 255);
			ZoneDrawRoundedFill(driver, L.okBtnRect, btnRad, btnBg);
			ZoneDrawRoundedBorder(driver, L.okBtnRect, btnRad, btnBd);
			const wchar_t* okTxt = unselectCancelOnly ? dataManager.GetSysString(1212)
				: ((okBtn && okBtn->getText() && okBtn->getText()[0]) ? okBtn->getText() : dataManager.GetSysString(1211));
			if(hdrFont)
				hdrFont->drawUstring(okTxt, L.okBtnRect, btnFg, true, true, &L.okBtnRect);
		} else if(guiFont) {
			wchar_t hintBuf[128] = L"请点击选择目标卡片";
			if(isInteractiveSelect && dInfo.curMsg == MSG_SELECT_CARD) {
				int rem = std::max<int>(0, dField.select_min - static_cast<int>(dField.selected_cards.size()));
				if(rem > 0) {
					if(gameConf.confirm_card_select && dField.select_max == 1) {
						if(dField.select_cancelable && dField.selected_cards.empty())
							myswprintf(hintBuf, L"点击选择，双击或点确定执行（右键可取消）");
						else
							myswprintf(hintBuf, L"点击选择卡片，双击或点确定执行");
					} else if(dField.select_cancelable && dField.selected_cards.empty()) {
						myswprintf(hintBuf, L"请至少选择 %d 张卡片（右键可取消）", rem);
					} else {
						myswprintf(hintBuf, L"请至少选择 %d 张卡片", rem);
					}
				}
			} else if(isInteractiveSelect && dInfo.curMsg == MSG_SELECT_UNSELECT_CARD && gameConf.confirm_card_select && dField.select_max == 1) {
				myswprintf(hintBuf, L"点击选择卡片，双击或点确定执行");
			} else if(isInteractiveSelect && dInfo.curMsg == MSG_SORT_CARD) {
				myswprintf(hintBuf, L"请依次点击卡片确定顺序");
			}
			guiFont->drawUstring(hintBuf, L.footerRect, irr::video::SColor(200, 156, 174, 198), true, true, &L.footerRect);
		}

		// 窗口外框
		ZoneDrawRoundedBorder(driver, wr, L.panelRad, frameBorder);

		// 悬停卡片附加信息浮层（仅顶层窗口渲染）
		if(idx == drawCount - 1 && hoveredItemIdx >= 0 && hoveredItemIdx < static_cast<int>(L.items.size())) {
			const int origIdx = L.items[hoveredItemIdx].origIndex;
			if(origIdx >= 0 && origIdx < static_cast<int>(cards.size()) && cards[origIdx]) {
				std::wstring tipStr = dField.BuildCardInfoInListText(cards[origIdx]);
				if(!tipStr.empty() && guiFont) {
					const irr::s32 maxTipW = std::max<irr::s32>(220, static_cast<irr::s32>(320.0f * uiScale + 0.5f));
					std::wstring wrapped = SetStaticText(nullptr, static_cast<irr::u32>(maxTipW), guiFont, tipStr.c_str());
					auto dim = guiFont->getDimension(wrapped.c_str());
					const irr::s32 tPadX = std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * uiScale + 0.5f));
					const irr::s32 tPadY = std::max<irr::s32>(6, static_cast<irr::s32>(7.0f * uiScale + 0.5f));
					const irr::s32 tw = static_cast<irr::s32>(dim.Width) + tPadX * 2;
					const irr::s32 th = static_cast<irr::s32>(dim.Height) + tPadY * 2;
					irr::s32 tx = (hoveredCardScreenRc.UpperLeftCorner.X + hoveredCardScreenRc.LowerRightCorner.X) / 2 - tw / 2;
					irr::s32 ty = hoveredCardScreenRc.LowerRightCorner.Y + 6;
					if(ty + th > static_cast<irr::s32>(window_size.Height) - 8)
						ty = hoveredCardScreenRc.UpperLeftCorner.Y - th - 6;
					if(tx < 8) tx = 8;
					if(tx + tw > static_cast<irr::s32>(window_size.Width) - 8)
						tx = static_cast<irr::s32>(window_size.Width) - 8 - tw;
					if(ty < 8) ty = 8;
					irr::core::recti tipRc(tx, ty, tx + tw, ty + th);
					irr::core::recti tipTxtRc(tx + tPadX, ty + tPadY, tx + tw - tPadX, ty + th - tPadY);
					ZoneDrawRoundedFill(driver, tipRc, 6, irr::video::SColor(246, 12, 18, 30));
					ZoneDrawRoundedBorder(driver, tipRc, 6, irr::video::SColor(215, 148, 163, 184));
					guiFont->drawUstring(wrapped, tipTxtRc, irr::video::SColor(255, 241, 245, 249), false, false, &tipTxtRc);
				}
			}
		}
	}

	// 若有更高层级的弹窗可见，重绘到网格上方避免遮挡
	irr::gui::IGUIElement* overlays[] = {
		wOptions, wQuery, wMessage, wACMessage, wSurrender, wCmdMenu, stTip
	};
	for(auto* el : overlays) {
		if(el && el->isVisible())
			el->draw();
	}
}

void Game::DrawHandSelect() {
	if(!gameConf.modern_ui || is_building)
		return;
	if(wBigCard && wBigCard->isVisible())
		return;
	if(!wHand || !wHand->isVisible())
		return;

	const HandSelectLayout L = BuildHandSelectLayout();
	const irr::core::recti& wr = L.winRect;
	if(wr.getWidth() < 8 || wr.getHeight() < 8)
		return;

	const float uiScale = std::min(xScale, yScale);
	const irr::video::SColor frameBorder(195, 56, 160, 224);

	// 外阴影 + 主体圆角底板
	ZoneDrawSoftShadow(driver, wr, L.panelRad);
	ZoneDrawRoundedFill(driver, wr, L.panelRad, irr::video::SColor(246, 15, 22, 36));

	bool fading = false;
	for(const auto& fu : fadingList) {
		if(fu.guiFading == wHand && fu.fadingFrame > 0) {
			fading = true;
			break;
		}
	}
	if(fading) {
		ZoneDrawRoundedBorder(driver, wr, L.panelRad, frameBorder);
		return;
	}

	// 标题栏底色 + 顶部蓝青强调条 + 分割线
	ZoneDrawRoundedFill(driver, L.headerRect, L.panelRad, irr::video::SColor(250, 21, 31, 50), nullptr, true, false);
	const irr::s32 accentInset = std::max<irr::s32>(4, L.panelRad - 1);
	const irr::s32 accentH = std::max<irr::s32>(2, static_cast<irr::s32>(2.5f * uiScale + 0.5f));
	if(wr.getWidth() > accentInset * 2 + 4) {
		driver->draw2DRectangle(irr::video::SColor(235, 56, 189, 248),
			irr::core::recti(wr.UpperLeftCorner.X + accentInset, wr.UpperLeftCorner.Y + 1,
				wr.LowerRightCorner.X - accentInset, wr.UpperLeftCorner.Y + 1 + accentH));
	}
	driver->draw2DRectangle(irr::video::SColor(84, 86, 112, 148),
		irr::core::recti(wr.UpperLeftCorner.X + 1, L.headerRect.LowerRightCorner.Y,
			wr.LowerRightCorner.X - 1, L.headerRect.LowerRightCorner.Y + 1));

	// 标题栏：左侧蓝色胶囊徽章 + 标题文字（扣除顶部强调条高度后严格垂直居中）
	auto* hdrFont = titleFont ? titleFont : guiFont;
	const irr::s32 hdrContentTop = L.headerRect.UpperLeftCorner.Y + accentH + 1;
	const irr::s32 hdrContentH = std::max<irr::s32>(20, L.headerRect.LowerRightCorner.Y - hdrContentTop);
	const irr::s32 hCy = (hdrContentTop + L.headerRect.LowerRightCorner.Y) / 2;
	irr::s32 titleLeft = wr.UpperLeftCorner.X + L.padX;
	const irr::s32 titleRight = wr.LowerRightCorner.X - L.padX;
	{
		const wchar_t* badgeTxt = L"猜拳";
		auto* badgeFont = guiFont ? guiFont : hdrFont;
		const irr::s32 pw = badgeFont
			? (static_cast<irr::s32>(badgeFont->getDimension(badgeTxt).Width) + std::max<irr::s32>(14, L.padX))
			: static_cast<irr::s32>(46.0f * uiScale + 0.5f);
		const irr::s32 ph = std::max<irr::s32>(20, hdrContentH - std::max<irr::s32>(10, static_cast<irr::s32>(12.0f * uiScale + 0.5f)));
		irr::core::recti badgeRc(titleLeft, hCy - ph / 2, titleLeft + pw, hCy + ph / 2);
		ZoneDrawRoundedFill(driver, badgeRc, 5, irr::video::SColor(242, 20, 76, 124));
		ZoneDrawRoundedBorder(driver, badgeRc, 5, irr::video::SColor(245, 56, 189, 248));
		if(badgeFont)
			badgeFont->drawUstring(badgeTxt, badgeRc, irr::video::SColor(255, 240, 249, 255), true, true, &badgeRc);
		titleLeft = badgeRc.LowerRightCorner.X + std::max<irr::s32>(8, static_cast<irr::s32>(10.0f * uiScale + 0.5f));
	}
	if(hdrFont && titleRight > titleLeft + 10) {
		const wchar_t* titleTxt = (dInfo.curMsg == MSG_ROCK_PAPER_SCISSORS) ? L"请选择出拳" : L"决定先攻 / 后攻";
		irr::core::recti titleRc(titleLeft, hdrContentTop, titleRight, L.headerRect.LowerRightCorner.Y);
		hdrFont->drawUstring(titleTxt, titleRc, irr::video::SColor(255, 241, 245, 249), false, true, &titleRc);
	}

	// 3 枚 1:1 纯图标按钮：默认统一深蓝框，悬停亮金发光框
	for(int i = 0; i < 3; ++i) {
		const irr::core::recti& rc = L.tileRect[i];
		irr::video::ITexture* tex = imageManager.tHand[i];
		if(tex) {
			Draw2DImageFiltered(driver, tex, rc, nullptr, true);
		} else {
			driver->draw2DRectangle(irr::video::SColor(235, 16, 25, 43), rc);
		}

		if(i == hand_select_hover) {
			driver->draw2DRectangle(irr::video::SColor(24, 255, 255, 255), rc);
			irr::core::recti halo(rc.UpperLeftCorner.X - 2, rc.UpperLeftCorner.Y - 2,
				rc.LowerRightCorner.X + 2, rc.LowerRightCorner.Y + 2);
			irr::core::recti rim(rc.UpperLeftCorner.X - 1, rc.UpperLeftCorner.Y - 1,
				rc.LowerRightCorner.X + 1, rc.LowerRightCorner.Y + 1);
			ZoneDrawRoundedBorder(driver, halo, 3, irr::video::SColor(145, 250, 216, 89));
			ZoneDrawRoundedBorder(driver, rim, 2, irr::video::SColor(255, 254, 232, 118));
			ZoneDrawRoundedBorder(driver, rc, 1, irr::video::SColor(235, 254, 224, 92));
		} else {
			ZoneDrawRoundedBorder(driver, rc, 1, irr::video::SColor(165, 56, 168, 232));
		}
	}

	// 窗口外框
	ZoneDrawRoundedBorder(driver, wr, L.panelRad, frameBorder);

	// 若有更高层级的弹窗可见，重绘到上方避免遮挡
	irr::gui::IGUIElement* overlays[] = {
		wOptions, wQuery, wMessage, wACMessage, wSurrender, wCmdMenu, stTip
	};
	for(auto* el : overlays) {
		if(el && el->isVisible())
			el->draw();
	}
}

namespace {
constexpr float kAtkPi = 3.14159265f;

const irr::video::SMaterial& GetAttackBackMaterial(bool ignoreZ = false) {
	static bool inited = false;
	static irr::video::SMaterial matZ;
	static irr::video::SMaterial matNoZ;
	if(!inited) {
		matZ.Lighting = false;
		matZ.ZWriteEnable = irr::video::EZW_OFF;
		matZ.ZBuffer = irr::video::ECFN_LESSEQUAL;
		matZ.setFlag(irr::video::EMF_BACK_FACE_CULLING, false);
		matZ.ColorMaterial = irr::video::ECM_DIFFUSE;
		matZ.MaterialType = irr::video::EMT_ONETEXTURE_BLEND;
		matZ.MaterialTypeParam = irr::video::pack_textureBlendFunc(
			irr::video::EBF_SRC_ALPHA,
			irr::video::EBF_ONE_MINUS_SRC_ALPHA,
			irr::video::EMFN_MODULATE_1X,
			irr::video::EAS_VERTEX_COLOR);
		matNoZ = matZ;
		matNoZ.ZBuffer = irr::video::ECFN_ALWAYS;
		inited = true;
	}
	return ignoreZ ? matNoZ : matZ;
}

const irr::video::SMaterial& GetAttackGlowMaterial(bool ignoreZ = false) {
	static bool inited = false;
	static irr::video::SMaterial matZ;
	static irr::video::SMaterial matNoZ;
	if(!inited) {
		matZ.Lighting = false;
		matZ.ZWriteEnable = irr::video::EZW_OFF;
		matZ.ZBuffer = irr::video::ECFN_LESSEQUAL;
		matZ.setFlag(irr::video::EMF_BACK_FACE_CULLING, false);
		matZ.ColorMaterial = irr::video::ECM_DIFFUSE;
		matZ.MaterialType = irr::video::EMT_ONETEXTURE_BLEND;
		matZ.MaterialTypeParam = irr::video::pack_textureBlendFunc(
			irr::video::EBF_SRC_ALPHA,
			irr::video::EBF_ONE,
			irr::video::EMFN_MODULATE_1X,
			irr::video::EAS_VERTEX_COLOR);
		matNoZ = matZ;
		matNoZ.ZBuffer = irr::video::ECFN_ALWAYS;
		inited = true;
	}
	return ignoreZ ? matNoZ : matZ;
}

irr::video::SMaterial MakeAttackTexMaterial(irr::video::ITexture* tex, bool additive, bool useTexAlpha, bool ignoreZ) {
	irr::video::SMaterial mat;
	mat.Lighting = false;
	mat.ZWriteEnable = irr::video::EZW_OFF;
	mat.ZBuffer = ignoreZ ? irr::video::ECFN_ALWAYS : irr::video::ECFN_LESSEQUAL;
	mat.setFlag(irr::video::EMF_BACK_FACE_CULLING, false);
	mat.setFlag(irr::video::EMF_BILINEAR_FILTER, true);
	mat.ColorMaterial = irr::video::ECM_DIFFUSE;
	mat.MaterialType = irr::video::EMT_ONETEXTURE_BLEND;
	irr::u32 alphaSrc = useTexAlpha
		? static_cast<irr::u32>(irr::video::EAS_TEXTURE | irr::video::EAS_VERTEX_COLOR)
		: static_cast<irr::u32>(irr::video::EAS_VERTEX_COLOR);
	mat.MaterialTypeParam = irr::video::pack_textureBlendFunc(
		irr::video::EBF_SRC_ALPHA,
		additive ? irr::video::EBF_ONE : irr::video::EBF_ONE_MINUS_SRC_ALPHA,
		irr::video::EMFN_MODULATE_1X,
		alphaSrc);
	mat.setTexture(0, tex);
	return mat;
}

irr::video::SColor AtkCol(float alpha, irr::u32 r, irr::u32 g, irr::u32 b) {
	float cl = std::max(0.0f, std::min(1.0f, alpha));
	return irr::video::SColor(static_cast<irr::u32>(cl * 255.0f + 0.5f), r, g, b);
}

void DrawGlowSlash(irr::video::IVideoDriver* driver, const irr::core::vector3df& center,
	const irr::core::vector3df& dirUnit, float halfLen, float halfWidth, irr::video::SColor colCore) {
	if(colCore.getAlpha() == 0 || halfLen <= 0.001f || halfWidth <= 0.001f)
		return;
	irr::core::vector3df perp(-dirUnit.Y, dirUnit.X, 0.0f);
	irr::video::SColor colZero(0, colCore.getRed(), colCore.getGreen(), colCore.getBlue());
	const irr::core::vector3df nrm(0.0f, 0.0f, 1.0f);
	const irr::core::vector2df uv(0.0f, 0.0f);
	irr::video::S3DVertex verts[5];
	verts[0] = irr::video::S3DVertex(center, nrm, colCore, uv);
	verts[1] = irr::video::S3DVertex(center + dirUnit * halfLen, nrm, colZero, uv);
	verts[2] = irr::video::S3DVertex(center - dirUnit * halfLen, nrm, colZero, uv);
	verts[3] = irr::video::S3DVertex(center + perp * halfWidth, nrm, colZero, uv);
	verts[4] = irr::video::S3DVertex(center - perp * halfWidth, nrm, colZero, uv);
	static const irr::u16 idx[12] = { 0, 1, 3, 0, 3, 2, 0, 2, 4, 0, 4, 1 };
	driver->drawVertexPrimitiveList(verts, 5, idx, 4, irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLES);
}

void DrawChevron(irr::video::IVideoDriver* driver, const irr::core::vector3df& center,
	const irr::core::vector3df& tangent, const irr::core::vector3df& side,
	float tipLen, float wingW, float sweepBack, float thick,
	irr::video::SColor colFront, irr::video::SColor colBack) {
	if(colFront.getAlpha() == 0 && colBack.getAlpha() == 0)
		return;
	irr::core::vector3df f0 = center + tangent * tipLen;
	irr::core::vector3df b0 = f0 - tangent * thick;
	irr::core::vector3df fL = center - tangent * sweepBack - side * wingW;
	irr::core::vector3df bL = fL - tangent * (thick * 0.92f);
	irr::core::vector3df fR = center - tangent * sweepBack + side * wingW;
	irr::core::vector3df bR = fR - tangent * (thick * 0.92f);
	const irr::core::vector3df nrm(0.0f, 0.0f, 1.0f);
	const irr::core::vector2df uv(0.0f, 0.0f);
	irr::video::S3DVertex v[6] = {
		irr::video::S3DVertex(f0, nrm, colFront, uv),
		irr::video::S3DVertex(b0, nrm, colBack, uv),
		irr::video::S3DVertex(fL, nrm, colFront, uv),
		irr::video::S3DVertex(bL, nrm, colBack, uv),
		irr::video::S3DVertex(fR, nrm, colFront, uv),
		irr::video::S3DVertex(bR, nrm, colBack, uv)
	};
	static const irr::u16 idx[12] = { 0, 2, 1, 1, 2, 3, 0, 1, 4, 1, 5, 4 };
	driver->drawVertexPrimitiveList(v, 6, idx, 4, irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLES);
}

void DrawDiamondFrame(irr::video::IVideoDriver* driver, const irr::core::vector3df& center,
	float rIn, float rOut, float rotRad, irr::video::SColor col) {
	if(col.getAlpha() == 0 || rOut <= rIn)
		return;
	const irr::core::vector3df nrm(0.0f, 0.0f, 1.0f);
	const irr::core::vector2df uv(0.0f, 0.0f);
	irr::video::S3DVertex v[10];
	irr::u16 idx[10];
	for(int i = 0; i <= 4; ++i) {
		float ang = rotRad + (kAtkPi * 0.5f) * i;
		float ca = cosf(ang);
		float sa = sinf(ang);
		v[i * 2] = irr::video::S3DVertex(irr::core::vector3df(center.X + ca * rIn, center.Y + sa * rIn, center.Z), nrm, col, uv);
		v[i * 2 + 1] = irr::video::S3DVertex(irr::core::vector3df(center.X + ca * rOut, center.Y + sa * rOut, center.Z), nrm, col, uv);
		idx[i * 2] = static_cast<irr::u16>(i * 2);
		idx[i * 2 + 1] = static_cast<irr::u16>(i * 2 + 1);
	}
	driver->drawVertexPrimitiveList(v, 10, idx, 8, irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLE_STRIP);
}

void DrawSoftCardShadow(irr::video::IVideoDriver* driver, const irr::core::vector3df& center,
	float rotZ, float halfW, float halfH, float scale, float alpha) {
	if(alpha <= 0.005f)
		return;
	float iw = halfW * 0.85f * scale;
	float ih = halfH * 0.85f * scale;
	float ow = halfW * 1.12f * scale;
	float oh = halfH * 1.12f * scale;
	float cs = cosf(rotZ);
	float sn = sinf(rotZ);
	auto xform = [&](float lx, float ly) -> irr::core::vector3df {
		return irr::core::vector3df(center.X + lx * cs - ly * sn, center.Y + lx * sn + ly * cs, center.Z);
	};
	const irr::core::vector3df nrm(0.0f, 0.0f, 1.0f);
	const irr::core::vector2df uv(0.0f, 0.0f);
	irr::video::SColor cIn = AtkCol(alpha, 5, 9, 18);
	irr::video::SColor cOut(0, 5, 9, 18);
	irr::video::S3DVertex v[8] = {
		irr::video::S3DVertex(xform(-iw, -ih), nrm, cIn, uv),
		irr::video::S3DVertex(xform( iw, -ih), nrm, cIn, uv),
		irr::video::S3DVertex(xform( iw,  ih), nrm, cIn, uv),
		irr::video::S3DVertex(xform(-iw,  ih), nrm, cIn, uv),
		irr::video::S3DVertex(xform(-ow, -oh), nrm, cOut, uv),
		irr::video::S3DVertex(xform( ow, -oh), nrm, cOut, uv),
		irr::video::S3DVertex(xform( ow,  oh), nrm, cOut, uv),
		irr::video::S3DVertex(xform(-ow,  oh), nrm, cOut, uv)
	};
	static const irr::u16 idx[30] = {
		0, 1, 2, 0, 2, 3,
		4, 5, 1, 4, 1, 0,
		5, 6, 2, 5, 2, 1,
		6, 7, 3, 6, 3, 2,
		7, 4, 0, 7, 0, 3
	};
	driver->drawVertexPrimitiveList(v, 8, idx, 10, irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLES);
}
} // namespace

void Game::DrawAttackEffects() {
	// 实时校验攻防双方是否仍在怪兽区（防战斗卷回/炸卡/弹回手/月书导致引导线悬空）
	if(atk_beam_active && atk_beam_fade == 0) {
		bool atkValid = false;
		if(atk_fx_attacker && (atk_fx_player == 0 || atk_fx_player == 1)) {
			for(ClientCard* c : dField.mzone[atk_fx_player]) {
				if(c == atk_fx_attacker) {
					atkValid = !(c->position & POS_FACEDOWN);
					break;
				}
			}
		}
		bool tgtValid = atk_fx_direct;
		if(!atk_fx_direct && atk_fx_target && (atk_fx_player == 0 || atk_fx_player == 1)) {
			int defPlayer = 1 - atk_fx_player;
			for(ClientCard* c : dField.mzone[defPlayer]) {
				if(c == atk_fx_target) {
					tgtValid = true;
					break;
				}
			}
		}
		if(!atkValid || !tgtValid)
			ClearAttackGuide(true);
	}

	bool hasTrails = false;
	for(int i = 0; i < 3; ++i) {
		if(atk_trails[i].life > 0) {
			hasTrails = true;
			break;
		}
	}
	bool hasAny = atk_beam_active || atk_motion_active || hasTrails || (atk_hitflash_frame > 0) || (atk_impact_frame > 0);
	if(!hasAny)
		return;

	driver->setTransform(irr::video::ETS_WORLD, irr::core::IdentityMatrix);

	bool isOpp = (atk_fx_player == 1);
	irr::u32 dR = isOpp ? 84 : 12;
	irr::u32 dG = isOpp ? 24 : 48;
	irr::u32 dB = isOpp ? 38 : 74;
	irr::u32 oR = isOpp ? 251 : 56;
	irr::u32 oG = isOpp ? 90 : 189;
	irr::u32 oB = isOpp ? 104 : 248;
	irr::u32 mR = isOpp ? 255 : 186;
	irr::u32 mG = isOpp ? 152 : 230;
	irr::u32 mB = isOpp ? 162 : 253;
	irr::u32 cR = isOpp ? 255 : 240;
	irr::u32 cG = isOpp ? 241 : 249;
	irr::u32 cB = isOpp ? 243 : 255;

	float cardHalfW = std::max(0.20f, fabsf(matManager.vCardFront[0].Pos.X));
	float cardHalfH = std::max(0.30f, fabsf(matManager.vCardFront[0].Pos.Y));

	// 1. 物理浮空贴地投影（严格对齐真卡尺寸）
	if(atk_motion_active && atk_motion_attacker) {
		float liftH = atk_motion_attacker->curPos.Z - atk_home_pos.Z;
		if(liftH > 0.03f) {
			float hNorm = std::min(1.0f, liftH / 1.15f);
			float shAlpha = 0.38f * std::min(1.0f, liftH / 0.25f) * (1.0f - 0.30f * hNorm);
			float shScale = 1.0f + 0.10f * hNorm;
			irr::core::vector3df shPos(
				atk_motion_attacker->curPos.X + 0.04f * liftH,
				atk_motion_attacker->curPos.Y + 0.08f * liftH,
				0.015f);
			driver->setMaterial(GetAttackBackMaterial(false));
			DrawSoftCardShadow(driver, shPos, atk_motion_attacker->curRot.Z, cardHalfW, cardHalfH, shScale, shAlpha);
		}
	}

	// 2. 俯冲阶段能量残影（直接复用 vCardFront 顶点与 UV，1:1 对齐）
	if(hasTrails) {
		for(int i = 2; i >= 0; --i) {
			const auto& tr = atk_trails[i];
			if(tr.life <= 0 || !tr.code)
				continue;
			auto* tex = imageManager.GetTexture(tr.code, false);
			if(!tex)
				continue;
			float ratio = static_cast<float>(tr.life) / static_cast<float>(std::max(1, tr.maxLife));
			irr::video::SColor tc = AtkCol(0.26f * ratio * ratio, mR, mG, mB);
			irr::core::matrix4 mTrail;
			mTrail.setTranslation(tr.pos - irr::core::vector3df(0.0f, 0.0f, 0.012f));
			mTrail.setRotationRadians(tr.rot);
			driver->setTransform(irr::video::ETS_WORLD, mTrail);
			irr::video::SMaterial mat = MakeAttackTexMaterial(tex, true, false, false);
			driver->setMaterial(mat);
			irr::video::S3DVertex qv[4];
			for(int k = 0; k < 4; ++k) {
				qv[k] = matManager.vCardFront[k];
				qv[k].Color = tc;
			}
			driver->drawVertexPrimitiveList(qv, 4, matManager.iRectangle, 2);
		}
		driver->setTransform(irr::video::ETS_WORLD, irr::core::IdentityMatrix);
	}

	// 3. 防方卡片表面短促受击闪白（严格贴合防方卡面）
	if(atk_hitflash_frame > 0 && atk_motion_defender && (atk_fx_player == 0 || atk_fx_player == 1)) {
		bool defAlive = false;
		for(ClientCard* c : dField.mzone[1 - atk_fx_player]) {
			if(c == atk_motion_defender) {
				defAlive = true;
				break;
			}
		}
		if(defAlive) {
			float fRatio = static_cast<float>(atk_hitflash_frame) / static_cast<float>(std::max(1, atk_hitflash_max));
			float peak = atk_heavy_hit ? 0.78f : 0.64f;
			irr::video::SColor fc = AtkCol(peak * fRatio * fRatio, 255, 252, 245);
			irr::core::matrix4 mFlash;
			mFlash.setTranslation(atk_motion_defender->curPos + irr::core::vector3df(0.0f, 0.0f, 0.03f));
			mFlash.setRotationRadians(atk_motion_defender->curRot);
			driver->setTransform(irr::video::ETS_WORLD, mFlash);
			driver->setMaterial(GetAttackGlowMaterial(false));
			irr::video::S3DVertex fv[4];
			for(int k = 0; k < 4; ++k) {
				fv[k] = matManager.vCardFront[k];
				fv[k].Pos.X *= 1.02f;
				fv[k].Pos.Y *= 1.02f;
				fv[k].Color = fc;
			}
			driver->drawVertexPrimitiveList(fv, 4, matManager.iRectangle, 2);
			driver->setTransform(irr::video::ETS_WORLD, irr::core::IdentityMatrix);
		}
	}

	// 4. MD 风格攻击宣言引导线（位于 3D 牌桌层；稀疏折线 + 箭簇直指锁框中心）
	if(atk_beam_active) {
		++atk_anim_frame;
		float reveal = std::min(1.0f, static_cast<float>(atk_anim_frame) / 10.0f);
		float fade = (atk_beam_fade > 0)
			? (static_cast<float>(atk_beam_fade) / static_cast<float>(std::max(1, atk_beam_fade_max)))
			: 1.0f;
		float flow = fmodf(static_cast<float>(atk_anim_frame) * 0.044f, 1.0f);
		float breath = 0.88f + 0.12f * sinf(static_cast<float>(atk_anim_frame) * 0.16f);

		irr::core::vector3df diff(atk_end.X - atk_start.X, atk_end.Y - atk_start.Y, 0.0f);
		float dist = diff.getLength();
		irr::core::vector3df fwd = (dist > 0.001f) ? (diff / dist) : irr::core::vector3df(0.0f, isOpp ? 1.0f : -1.0f, 0.0f);
		irr::core::vector3df side(-fwd.Y, fwd.X, 0.0f);
		float arcH = std::max(0.30f, std::min(0.82f, dist * 0.15f));

		auto evalArc = [&](float t) -> irr::core::vector3df {
			return irr::core::vector3df(
				atk_start.X + diff.X * t,
				atk_start.Y + diff.Y * t,
				0.12f + 4.0f * arcH * t * (1.0f - t));
		};
		auto evalTan = [&](float t) -> irr::core::vector3df {
			float t0 = std::max(0.0f, t - 0.015f);
			float t1 = std::min(1.0f, t + 0.015f);
			irr::core::vector3df tv = evalArc(t1) - evalArc(t0);
			float len = tv.getLength();
			return (len > 0.0001f) ? (tv / len) : fwd;
		};

		constexpr int kSegs = 28;
		irr::video::S3DVertex vBackL[(kSegs + 1) * 2];
		irr::video::S3DVertex vBackR[(kSegs + 1) * 2];
		irr::video::S3DVertex vGlowL[(kSegs + 1) * 2];
		irr::video::S3DVertex vGlowR[(kSegs + 1) * 2];
		irr::video::S3DVertex vCoreL[(kSegs + 1) * 2];
		irr::video::S3DVertex vCoreR[(kSegs + 1) * 2];
		irr::u16 idx[(kSegs + 1) * 2];
		const irr::core::vector3df nrm(0.0f, 0.0f, 1.0f);
		const irr::core::vector2df uv(0.0f, 0.0f);
		const irr::video::SColor dZero(0, dR, dG, dB);
		const irr::video::SColor oZero(0, oR, oG, oB);
		const irr::video::SColor cZero(0, cR, cG, cB);

		for(int i = 0; i <= kSegs; ++i) {
			float u = static_cast<float>(i) / kSegs;
			float t = u * reveal;
			irr::core::vector3df p = evalArc(t);
			float endEnv = sinf(kAtkPi * std::min(1.0f, u));
			float bW = 0.070f * (0.55f + 0.45f * endEnv);
			float gW = 0.064f * (0.50f + 0.50f * endEnv);
			float cW = 0.019f * (0.45f + 0.55f * endEnv);

			irr::video::SColor bCol = AtkCol((0.42f + 0.24f * endEnv) * fade, dR, dG, dB);
			irr::video::SColor gCol = AtkCol((0.30f + 0.28f * endEnv) * breath * fade, oR, oG, oB);
			irr::video::SColor cCol = AtkCol((0.68f + 0.28f * endEnv) * breath * fade, cR, cG, cB);

			vBackL[i * 2] = irr::video::S3DVertex(p, nrm, bCol, uv);
			vBackL[i * 2 + 1] = irr::video::S3DVertex(p - side * bW, nrm, dZero, uv);
			vBackR[i * 2] = irr::video::S3DVertex(p, nrm, bCol, uv);
			vBackR[i * 2 + 1] = irr::video::S3DVertex(p + side * bW, nrm, dZero, uv);

			irr::core::vector3df pG = p + irr::core::vector3df(0, 0, 0.008f);
			vGlowL[i * 2] = irr::video::S3DVertex(pG, nrm, gCol, uv);
			vGlowL[i * 2 + 1] = irr::video::S3DVertex(pG - side * gW, nrm, oZero, uv);
			vGlowR[i * 2] = irr::video::S3DVertex(pG, nrm, gCol, uv);
			vGlowR[i * 2 + 1] = irr::video::S3DVertex(pG + side * gW, nrm, oZero, uv);

			irr::core::vector3df pC = p + irr::core::vector3df(0, 0, 0.015f);
			vCoreL[i * 2] = irr::video::S3DVertex(pC, nrm, cCol, uv);
			vCoreL[i * 2 + 1] = irr::video::S3DVertex(pC - side * cW, nrm, cZero, uv);
			vCoreR[i * 2] = irr::video::S3DVertex(pC, nrm, cCol, uv);
			vCoreR[i * 2 + 1] = irr::video::S3DVertex(pC + side * cW, nrm, cZero, uv);

			idx[i * 2] = static_cast<irr::u16>(i * 2);
			idx[i * 2 + 1] = static_cast<irr::u16>(i * 2 + 1);
		}

		int numChev = std::max(2, std::min(6, static_cast<int>(dist / 0.68f)));
		irr::core::vector3df tipPos = evalArc(reveal);
		irr::core::vector3df tipTan = evalTan(reveal);
		float lockP = (reveal > 0.65f) ? std::min(1.0f, (reveal - 0.65f) / 0.35f) : 0.0f;
		float lockScale = (1.38f - 0.38f * lockP) * (0.96f + 0.04f * breath);
		float lockRot = static_cast<float>(atk_anim_frame) * 0.025f;
		irr::core::vector3df dstCenter(atk_end.X, atk_end.Y, 0.11f);

		// Pass 1：半透深色衬底
		driver->setMaterial(GetAttackBackMaterial(false));
		driver->drawVertexPrimitiveList(vBackL, (kSegs + 1) * 2, idx, kSegs * 2, irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLE_STRIP);
		driver->drawVertexPrimitiveList(vBackR, (kSegs + 1) * 2, idx, kSegs * 2, irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLE_STRIP);

		for(int k = 0; k < numChev; ++k) {
			float t = (static_cast<float>(k) + flow) / static_cast<float>(numChev);
			if(t * dist < 0.22f || (reveal - t) * dist < 0.28f)
				continue;
			float env = sinf(kAtkPi * t);
			irr::core::vector3df cp = evalArc(t) + irr::core::vector3df(0, 0, 0.012f);
			irr::core::vector3df ct = evalTan(t);
			DrawChevron(driver, cp, ct, side, 0.11f, 0.17f, 0.08f, 0.085f,
				AtkCol(0.76f * env * fade, dR, dG, dB), AtkCol(0.18f * env * fade, dR, dG, dB));
		}
		if(reveal > 0.15f) {
			DrawChevron(driver, tipPos + irr::core::vector3df(0, 0, 0.018f), tipTan, side,
				0.17f, 0.23f, 0.105f, 0.135f,
				AtkCol(0.84f * fade, dR, dG, dB), AtkCol(0.45f * fade, dR, dG, dB));
		}
		if(lockP > 0.01f) {
			DrawDiamondFrame(driver, dstCenter, 0.30f * lockScale, 0.37f * lockScale, lockRot, AtkCol(0.68f * lockP * fade, dR, dG, dB));
		}

		// Pass 2：加法发光芯 + 流动折线 + 箭簇 + 目标菱形锁定框
		driver->setMaterial(GetAttackGlowMaterial(false));
		driver->drawVertexPrimitiveList(vGlowL, (kSegs + 1) * 2, idx, kSegs * 2, irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLE_STRIP);
		driver->drawVertexPrimitiveList(vGlowR, (kSegs + 1) * 2, idx, kSegs * 2, irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLE_STRIP);
		driver->drawVertexPrimitiveList(vCoreL, (kSegs + 1) * 2, idx, kSegs * 2, irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLE_STRIP);
		driver->drawVertexPrimitiveList(vCoreR, (kSegs + 1) * 2, idx, kSegs * 2, irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLE_STRIP);

		for(int k = 0; k < numChev; ++k) {
			float t = (static_cast<float>(k) + flow) / static_cast<float>(numChev);
			if(t * dist < 0.22f || (reveal - t) * dist < 0.28f)
				continue;
			float env = sinf(kAtkPi * t);
			irr::core::vector3df cp = evalArc(t) + irr::core::vector3df(0, 0, 0.022f);
			irr::core::vector3df ct = evalTan(t);
			DrawChevron(driver, cp, ct, side, 0.105f, 0.155f, 0.075f, 0.062f,
				AtkCol(0.88f * env * fade, oR, oG, oB), AtkCol(0.10f * env * fade, oR, oG, oB));
			DrawChevron(driver, cp + irr::core::vector3df(0, 0, 0.006f), ct, side, 0.102f, 0.135f, 0.065f, 0.028f,
				AtkCol(0.95f * env * fade, cR, cG, cB), AtkCol(0.15f * env * fade, mR, mG, mB));
		}
		if(reveal > 0.15f) {
			irr::core::vector3df tp = tipPos + irr::core::vector3df(0, 0, 0.026f);
			DrawChevron(driver, tp, tipTan, side, 0.165f, 0.205f, 0.092f, 0.105f,
				AtkCol(0.92f * fade, oR, oG, oB), AtkCol(0.28f * fade, oR, oG, oB));
			DrawChevron(driver, tp + irr::core::vector3df(0, 0, 0.006f), tipTan, side, 0.160f, 0.165f, 0.078f, 0.042f,
				AtkCol(1.00f * fade, cR, cG, cB), AtkCol(0.30f * fade, mR, mG, mB));
		}
		if(lockP > 0.01f) {
			irr::core::vector3df dc = dstCenter + irr::core::vector3df(0, 0, 0.012f);
			DrawDiamondFrame(driver, dc, 0.315f * lockScale, 0.355f * lockScale, lockRot, AtkCol(0.85f * lockP * fade, oR, oG, oB));
			DrawDiamondFrame(driver, dc + irr::core::vector3df(0, 0, 0.006f), 0.328f * lockScale, 0.342f * lockScale, lockRot, AtkCol(0.95f * lockP * fade, cR, cG, cB));
			for(int c = 0; c < 4; ++c) {
				float ang = lockRot + (kAtkPi * 0.5f) * c;
				irr::core::vector3df radDir(cosf(ang), sinf(ang), 0.0f);
				irr::core::vector3df inDir(-radDir.X, -radDir.Y, 0.0f);
				irr::core::vector3df tickPos = dc + radDir * (0.43f * lockScale);
				DrawGlowSlash(driver, tickPos, inDir, 0.085f * lockScale, 0.024f, AtkCol(0.90f * lockP * fade, cR, cG, cB));
			}
		}

		if(atk_beam_fade > 0) {
			--atk_beam_fade;
			if(atk_beam_fade == 0) {
				atk_beam_active = false;
				atk_fx_attacker = nullptr;
				atk_fx_target = nullptr;
			}
		}
	}

	// 5. 方案 C：极简战术菱形脉冲（框线加粗并略扩出卡边；ATK >= 3000 带延迟双层回波）
	if(atk_impact_frame > 0) {
		int maxF = std::max(2, atk_impact_max);
		float p = static_cast<float>(atk_impact_frame - 1) / static_cast<float>(maxF - 1);
		float u = 1.0f - p;
		float easeOut = 1.0f - u * u * u;
		float fade = u * u;
		irr::core::vector3df ic(atk_impact_pos.X, atk_impact_pos.Y, 0.36f);

		float rStart = atk_heavy_hit ? 0.30f : 0.26f;
		float rEnd = atk_heavy_hit ? 1.15f : 0.88f;
		float rMid = rStart + (rEnd - rStart) * easeOut;
		float halfThick = (atk_heavy_hit ? 0.048f : 0.036f) * (1.0f - 0.62f * p);
		float coreHalf = std::max(0.007f, halfThick * 0.40f);
		float pulseRot = kAtkPi * 0.25f + 0.20f * easeOut;

		// 主战术菱形脉冲（深色衬底防亮场泛白 + 主色与细白芯）
		driver->setMaterial(GetAttackBackMaterial(true));
		DrawDiamondFrame(driver, ic, std::max(0.01f, rMid - halfThick * 1.45f), rMid + halfThick * 1.45f,
			pulseRot, AtkCol((atk_heavy_hit ? 0.64f : 0.52f) * fade, dR, dG, dB));

		driver->setMaterial(GetAttackGlowMaterial(true));
		DrawDiamondFrame(driver, ic, std::max(0.01f, rMid - halfThick), rMid + halfThick,
			pulseRot, AtkCol((atk_heavy_hit ? 0.94f : 0.84f) * fade, oR, oG, oB));
		DrawDiamondFrame(driver, ic, std::max(0.01f, rMid - coreHalf), rMid + coreHalf,
			pulseRot, AtkCol((atk_heavy_hit ? 1.00f : 0.92f) * fade, cR, cG, cB));

		// 4 枚外扩角标（承接锁框四角爆散）
		if(p < 0.75f) {
			float tp = p / 0.75f;
			float tFade = (1.0f - tp) * (1.0f - tp);
			float tDist = rMid + (atk_heavy_hit ? 0.16f : 0.12f) * (0.4f + 0.6f * tp);
			float tLen = (atk_heavy_hit ? 0.17f : 0.13f) * (1.0f - 0.50f * tp);
			float tWid = (atk_heavy_hit ? 0.032f : 0.025f) * (1.0f - 0.48f * tp);
			for(int c = 0; c < 4; ++c) {
				float ang = pulseRot + (kAtkPi * 0.5f) * c;
				irr::core::vector3df radDir(cosf(ang), sinf(ang), 0.0f);
				DrawGlowSlash(driver, ic + radDir * tDist, radDir, tLen, tWid,
					AtkCol(0.90f * tFade, cR, cG, cB));
			}
		}

		// 极简接触亮芯（前 42% 帧闪现，交代接触瞬间）
		if(p < 0.42f) {
			float cp = p / 0.42f;
			float cFade = (1.0f - cp) * (1.0f - cp);
			float cRad = (atk_heavy_hit ? 0.26f : 0.18f) * (1.0f - 0.45f * cp);
			DrawDiamondFrame(driver, ic, 0.0f, cRad, pulseRot, AtkCol(0.95f * cFade, cR, cG, cB));
		}

		// 重击专属（ATK >= 3000）：延迟一拍的第二层菱形回波（扩出卡边）
		if(atk_heavy_hit && p > 0.14f) {
			float ep = (p - 0.14f) / 0.86f;
			float eu = 1.0f - ep;
			float eEase = 1.0f - eu * eu * eu;
			float eFade = eu * eu;
			float erMid = 0.22f + 0.66f * eEase;
			float eHalf = 0.024f * (1.0f - 0.55f * ep);
			float eCoreHalf = std::max(0.005f, eHalf * 0.38f);
			float eRot = kAtkPi * 0.25f - 0.14f * eEase;
			driver->setMaterial(GetAttackBackMaterial(true));
			DrawDiamondFrame(driver, ic, std::max(0.01f, erMid - eHalf * 1.45f), erMid + eHalf * 1.45f,
				eRot, AtkCol(0.50f * eFade, dR, dG, dB));
			driver->setMaterial(GetAttackGlowMaterial(true));
			DrawDiamondFrame(driver, ic, std::max(0.01f, erMid - eHalf), erMid + eHalf,
				eRot, AtkCol(0.90f * eFade, mR, mG, mB));
			DrawDiamondFrame(driver, ic, std::max(0.01f, erMid - eCoreHalf), erMid + eCoreHalf,
				eRot, AtkCol(0.92f * eFade, cR, cG, cB));
		}

		++atk_impact_frame;
		if(atk_impact_frame > maxF)
			atk_impact_frame = 0;
	}

	driver->setTransform(irr::video::ETS_WORLD, irr::core::IdentityMatrix);
}

void Game::DrawModernAttackReadyMarkers() {
	if(!gameConf.modern_ui || !driver)
		return;
	if(atk_motion_active || is_attacking)
		return;

	// 与 3D 引导线完全一致：使用当前 3D 相机矩阵，世界矩阵置为单位阵
	driver->setTransform(irr::video::ETS_WORLD, irr::core::IdentityMatrix);

	constexpr irr::u32 oR = 56, oG = 189, oB = 248;
	constexpr irr::u32 hiR = 240, hiG = 250, hiB = 255;

	auto lerpF = [](float a, float b, float t) -> float {
		return a + (b - a) * t;
	};
	auto lerpCol = [&](float a0, irr::u32 r0, irr::u32 g0, irr::u32 b0,
		float a1, irr::u32 r1, irr::u32 g1, irr::u32 b1, float t) -> irr::video::SColor {
		return AtkCol(
			lerpF(a0, a1, t),
			static_cast<irr::u32>(lerpF(static_cast<float>(r0), static_cast<float>(r1), t) + 0.5f),
			static_cast<irr::u32>(lerpF(static_cast<float>(g0), static_cast<float>(g1), t) + 0.5f),
			static_cast<irr::u32>(lerpF(static_cast<float>(b0), static_cast<float>(b1), t) + 0.5f));
	};
	// 快亮慢灭包络（easeOutCubic 快亮 + 二次衰减余晖）
	auto chasePulse = [](float phase, float start, float end) -> float {
		if(phase < start || phase > end)
			return 0.0f;
		float u = (phase - start) / (end - start);
		if(u < 0.22f) {
			float k = u / 0.22f;
			float inv = 1.0f - k;
			return 1.0f - inv * inv * inv;
		}
		float k = (u - 0.22f) / 0.78f;
		float inv = 1.0f - k;
		return inv * inv;
	};

	auto drawWing3D = [&](float cx, float apexY, float z, float dirY, float halfW, float drop, float thick, irr::video::SColor col) {
		if(col.getAlpha() == 0)
			return;
		float tipY = apexY - dirY * drop;
		float innerApexY = apexY - dirY * thick;
		float innerTipY = tipY - dirY * thick;
		const irr::core::vector3df nrm(0.0f, 0.0f, 1.0f);
		const irr::core::vector2df uv(0.0f, 0.0f);
		irr::video::S3DVertex v[6];
		v[0] = irr::video::S3DVertex(cx - halfW, tipY, z, nrm.X, nrm.Y, nrm.Z, col, uv.X, uv.Y);
		v[1] = irr::video::S3DVertex(cx, apexY, z, nrm.X, nrm.Y, nrm.Z, col, uv.X, uv.Y);
		v[2] = irr::video::S3DVertex(cx + halfW, tipY, z, nrm.X, nrm.Y, nrm.Z, col, uv.X, uv.Y);
		v[3] = irr::video::S3DVertex(cx - halfW, innerTipY, z, nrm.X, nrm.Y, nrm.Z, col, uv.X, uv.Y);
		v[4] = irr::video::S3DVertex(cx, innerApexY, z, nrm.X, nrm.Y, nrm.Z, col, uv.X, uv.Y);
		v[5] = irr::video::S3DVertex(cx + halfW, innerTipY, z, nrm.X, nrm.Y, nrm.Z, col, uv.X, uv.Y);
		static const irr::u16 idx[12] = { 0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4 };
		driver->drawVertexPrimitiveList(v, 6, idx, 4, irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLES);
	};

	auto drawBevelWing3D = [&](float cx, float apexY, float z, float dirY, float halfW, float drop, float thick,
		irr::video::SColor colOut, irr::video::SColor colMid, irr::video::SColor colIn) {
		float tipY = apexY - dirY * drop;
		float midApexY = apexY - dirY * (thick * 0.35f);
		float midTipY = tipY - dirY * (thick * 0.35f);
		float inApexY = apexY - dirY * thick;
		float inTipY = tipY - dirY * thick;
		const irr::core::vector3df nrm(0.0f, 0.0f, 1.0f);
		const irr::core::vector2df uv(0.0f, 0.0f);
		irr::video::S3DVertex v[9];
		// 外缘
		v[0] = irr::video::S3DVertex(cx - halfW, tipY, z, nrm.X, nrm.Y, nrm.Z, colOut, uv.X, uv.Y);
		v[1] = irr::video::S3DVertex(cx, apexY, z, nrm.X, nrm.Y, nrm.Z, colOut, uv.X, uv.Y);
		v[2] = irr::video::S3DVertex(cx + halfW, tipY, z, nrm.X, nrm.Y, nrm.Z, colOut, uv.X, uv.Y);
		// 中脊（35%）
		v[3] = irr::video::S3DVertex(cx - halfW, midTipY, z, nrm.X, nrm.Y, nrm.Z, colMid, uv.X, uv.Y);
		v[4] = irr::video::S3DVertex(cx, midApexY, z, nrm.X, nrm.Y, nrm.Z, colMid, uv.X, uv.Y);
		v[5] = irr::video::S3DVertex(cx + halfW, midTipY, z, nrm.X, nrm.Y, nrm.Z, colMid, uv.X, uv.Y);
		// 内缘
		v[6] = irr::video::S3DVertex(cx - halfW, inTipY, z, nrm.X, nrm.Y, nrm.Z, colIn, uv.X, uv.Y);
		v[7] = irr::video::S3DVertex(cx, inApexY, z, nrm.X, nrm.Y, nrm.Z, colIn, uv.X, uv.Y);
		v[8] = irr::video::S3DVertex(cx + halfW, inTipY, z, nrm.X, nrm.Y, nrm.Z, colIn, uv.X, uv.Y);
		static const irr::u16 idx[24] = {
			0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4,
			3, 4, 7, 3, 7, 6, 4, 5, 8, 4, 8, 7
		};
		driver->drawVertexPrimitiveList(v, 9, idx, 8, irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLES);
	};

	auto draw4LayerHoloWing = [&](float cx, float apexY, float z, float dirY, float halfW, float drop, float thick,
		float lit, float peakMul, bool hovered) {
		float vLit = std::max(0.0f, std::min(1.0f, lit * peakMul));
		// 1. 贴形浮空影（Alpha 85 -> 110）
		float shadowA = lerpF(85.0f / 255.0f, 110.0f / 255.0f, vLit);
		driver->setMaterial(GetAttackBackMaterial(false));
		drawWing3D(cx, apexY - dirY * 0.014f + dirY * 0.008f, z - 0.008f, dirY, halfW + 0.008f, drop + 0.004f, thick + 0.016f,
			AtkCol(shadowA, 6, 20, 38));
		// 2. 外围通透柔光晕（待机 Alpha 0.04 -> 0.58，悬停 +0.14）
		float haloA = lerpF(0.04f, 0.58f, vLit) + (hovered ? 0.14f : 0.0f);
		haloA = std::min(1.0f, haloA);
		driver->setMaterial(GetAttackGlowMaterial(false));
		drawWing3D(cx, apexY + dirY * 0.018f, z - 0.003f, dirY, halfW + 0.018f, drop + 0.009f, thick + 0.036f,
			AtkCol(haloA, oR, oG, oB));
		// 3. 核心双斜面玻璃体（休眠深蓝玻璃态 -> 通电高亮光翼态）
		driver->setMaterial(GetAttackBackMaterial(false));
		drawBevelWing3D(cx, apexY, z, dirY, halfW, drop, thick,
			lerpCol(0.50f, 32, 132, 198, 0.96f, 135, 228, 255, vLit),
			lerpCol(0.58f, 72, 178, 232, 1.00f, 245, 252, 255, vLit),
			lerpCol(0.36f, 14, 78, 138, 0.88f, 48, 185, 248, vLit));
		// 4. 中脊高光晶丝（宽度 0.24x，待机 Alpha 0.00 -> 0.78，悬停 +0.14）
		float ridgeA = lerpF(0.00f, 0.78f, vLit) + (hovered ? 0.14f : 0.0f);
		ridgeA = std::min(1.0f, ridgeA);
		if(ridgeA > 0.005f) {
			driver->setMaterial(GetAttackGlowMaterial(false));
			float ridgeThick = thick * 0.24f;
			float ridgeOffset = dirY * (thick * 0.35f - ridgeThick * 0.5f);
			drawWing3D(cx, apexY - ridgeOffset, z + 0.003f, dirY, halfW * 0.96f, drop * 0.96f, ridgeThick,
				AtkCol(ridgeA, hiR, hiG, hiB));
		}
	};

	const float tSec = device ? (static_cast<float>(device->getTimer()->getTime()) * 0.001f) : 0.0f;
	const float period = 1.15f;
	constexpr float cardHalfH = 0.50f;

	for(int p = 0; p < 2; ++p) {
		for(ClientCard* pcard : dField.mzone[p]) {
			if(!pcard || !(pcard->cmdFlag & COMMAND_ATTACK))
				continue;

			// 已结合直攻锚点核对：己方(controler==0)面向对手为 -Y，对手(controler==1)面向己方为 +Y
			const float dirY = (pcard->controler == 0) ? -1.0f : 1.0f;
			const bool hovered = (dField.hovered_card == pcard);

			const float baseX = pcard->curPos.X;
			const float baseY = pcard->curPos.Y + dirY * (cardHalfH + (hovered ? 0.028f : 0.0f));
			const float baseZ = pcard->curPos.Z + 0.045f + (hovered ? 0.025f : 0.0f);

			float phase = fmodf(tSec / period + static_cast<float>(pcard->sequence) * 0.16f, 1.0f);

			// 三拍接力窗口（[0.76, 1.00] 留出休止间歇）
			float litLower = chasePulse(phase, 0.00f, 0.44f);
			float litUpper = chasePulse(phase, 0.22f, 0.68f);
			if(hovered) {
				litLower = 0.38f + 0.62f * litLower;
				litUpper = 0.38f + 0.62f * litUpper;
			}

			// 第 2 道 · 下翼（第 1 拍先亮，峰值系数 0.92f）：半宽 0.172f，厚 0.058f
			draw4LayerHoloWing(baseX, baseY + dirY * 0.055f, baseZ, dirY, 0.172f, 0.117f, 0.058f,
				litLower, 0.92f, hovered);

			// 第 1 道 · 上翼（第 2 拍接力爆亮）：半宽 0.135f，厚 0.056f
			draw4LayerHoloWing(baseX, baseY + dirY * 0.180f, baseZ + 0.002f, dirY, 0.135f, 0.092f, 0.056f,
				litUpper, 1.00f, hovered);

			// 上飘回波（第 3 拍逸出）[0.32, 0.76]：easeOutQuad 前移 0 -> 0.095f，厚 0.016f，纯 #38BDF8
			if(phase >= 0.32f && phase <= 0.76f) {
				float eu = (phase - 0.32f) / 0.44f;
				float easeOutQuad = 1.0f - (1.0f - eu) * (1.0f - eu);
				float drift = 0.095f * easeOutQuad;
				float echoA = 0.0f;
				if(eu < 0.18f) {
					echoA = 0.58f * (eu / 0.18f);
				} else {
					float k = (eu - 0.18f) / 0.82f;
					float inv = 1.0f - k;
					echoA = 0.58f * inv * inv;
				}
				if(echoA > 0.01f) {
					driver->setMaterial(GetAttackBackMaterial(false));
					drawWing3D(baseX, baseY + dirY * (0.180f + drift), baseZ + 0.010f, dirY, 0.135f, 0.092f, 0.016f,
						AtkCol(echoA, oR, oG, oB));
				}
			}
		}
	}

	driver->setTransform(irr::video::ETS_WORLD, irr::core::IdentityMatrix);
}
}
