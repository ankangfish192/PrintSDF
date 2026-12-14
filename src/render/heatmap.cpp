#include "printsdf/heatmap.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace printsdf {
namespace {

constexpr float kPi = 3.14159265358979323846f;

float clamp01(float x) { return std::max(0.0f, std::min(1.0f, x)); }

int to_byte(float x) { return static_cast<int>(clamp01(x) * 255.0f + 0.5f); }

Vec3 ramp_color(float t) {
  static const Vec3 stops[5] = {
      {0.18f, 0.28f, 0.85f},  // blue
      {0.10f, 0.75f, 0.85f},  // cyan
      {0.20f, 0.82f, 0.32f},  // green
      {0.96f, 0.82f, 0.18f},  // yellow
      {0.88f, 0.12f, 0.10f},  // red
  };
  const float scaled = clamp01(t) * 4.0f;
  const int i = std::min(3, static_cast<int>(scaled));
  return lerp(stops[i], stops[i + 1], scaled - static_cast<float>(i));
}

Vec3 material_color(int id) {
  static const Vec3 palette[8] = {
      {0.95f, 0.45f, 0.28f}, {0.98f, 0.78f, 0.25f}, {0.52f, 0.82f, 0.35f},
      {0.25f, 0.78f, 0.72f}, {0.32f, 0.58f, 0.92f}, {0.66f, 0.42f, 0.90f},
      {0.92f, 0.42f, 0.68f}, {0.75f, 0.72f, 0.66f},
  };
  if (id < 0) return {0.55f, 0.55f, 0.58f};
  if (id == 0) return {0.55f, 0.68f, 0.85f};
  return palette[(id - 1) % 8];
}

bool vertex_known(const SurfaceAttributes& a, HeatmapMetric metric) {
  switch (metric) {
    case HeatmapMetric::kThicknessMedial:
      return a.thickness.normal_resolved && a.thickness.medial_2f > 0.0f;
    case HeatmapMetric::kThicknessNormal:
      return a.thickness.normal_resolved && a.thickness.normal_exit > 0.0f;
    case HeatmapMetric::kThicknessExit:
      return a.thickness.resolved > 0 && a.thickness.min_exit > 0.0f;
    case HeatmapMetric::kOverhang:
      return true;
    case HeatmapMetric::kMaterial:
      return a.material >= 0;
  }
  return false;
}

float vertex_value(const SurfaceAttributes& a, HeatmapMetric metric) {
  switch (metric) {
    case HeatmapMetric::kThicknessMedial:
      return a.thickness.medial_2f;
    case HeatmapMetric::kThicknessNormal:
      return a.thickness.normal_exit;
    case HeatmapMetric::kThicknessExit:
      return a.thickness.min_exit;
    case HeatmapMetric::kOverhang:
      return a.overhang_deg;
    case HeatmapMetric::kMaterial:
      return static_cast<float>(a.material);
  }
  return 0.0f;
}

bool is_thickness_metric(HeatmapMetric metric) {
  return metric == HeatmapMetric::kThicknessMedial ||
         metric == HeatmapMetric::kThicknessNormal ||
         metric == HeatmapMetric::kThicknessExit;
}

std::string html_escape(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    switch (c) {
      case '&':
        out += "&amp;";
        break;
      case '<':
        out += "&lt;";
        break;
      case '>':
        out += "&gt;";
        break;
      case '"':
        out += "&quot;";
        break;
      default:
        out += c;
    }
  }
  return out;
}

std::string bucket_name(int bucket, HeatmapMetric metric) {
  if (bucket < 0) return "unknown";
  if (metric == HeatmapMetric::kMaterial) return "mat_" + std::to_string(bucket);
  return "bucket_" + std::to_string(bucket);
}

Vec3 bucket_color(int bucket, HeatmapMetric metric) {
  if (bucket < 0) return {0.55f, 0.55f, 0.58f};
  if (metric == HeatmapMetric::kMaterial) return material_color(bucket);
  return ramp_color((static_cast<float>(bucket) + 0.5f) / 8.0f);
}

bool write_ply(const std::string& path, const Mesh& mesh,
               const std::vector<HeatmapVertex>& vertices) {
  if (vertices.size() != mesh.positions.size()) return false;
  std::ofstream f(path);
  if (!f) return false;
  f << "ply\nformat ascii 1.0\n";
  f << "comment PrintSDF surface heatmap\n";
  f << "element vertex " << mesh.positions.size() << "\n";
  f << "property float x\nproperty float y\nproperty float z\n";
  f << "property uchar red\nproperty uchar green\nproperty uchar blue\n";
  f << "element face " << mesh.triangles.size() << "\n";
  f << "property list uchar int vertex_indices\nend_header\n";
  f << std::fixed << std::setprecision(6);
  for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
    const Vec3& p = mesh.positions[i];
    const Vec3& c = vertices[i].color;
    f << p.x << ' ' << p.y << ' ' << p.z << ' ' << to_byte(c.x) << ' ' << to_byte(c.y) << ' '
      << to_byte(c.z) << '\n';
  }
  for (const auto& tri : mesh.triangles) {
    f << "3 " << tri[0] << ' ' << tri[1] << ' ' << tri[2] << '\n';
  }
  return static_cast<bool>(f);
}

bool write_obj_mtl(const std::string& obj_path, const std::string& mtl_path,
                   const std::string& mtl_name, const Mesh& mesh,
                   const std::vector<HeatmapVertex>& vertices, HeatmapMetric metric) {
  if (vertices.size() != mesh.positions.size()) return false;

  std::map<int, std::vector<int>> buckets;
  for (std::size_t i = 0; i < mesh.triangles.size(); ++i) {
    const auto& tri = mesh.triangles[i];
    const HeatmapVertex& a = vertices[tri[0]];
    const HeatmapVertex& b = vertices[tri[1]];
    const HeatmapVertex& c = vertices[tri[2]];
    int bucket = -1;
    if (a.known && b.known && c.known) {
      if (metric == HeatmapMetric::kMaterial) {
        bucket = static_cast<int>(a.value);
      } else {
        const float t = (a.color_t + b.color_t + c.color_t) / 3.0f;
        bucket = std::max(0, std::min(7, static_cast<int>(t * 8.0f)));
      }
    }
    buckets[bucket].push_back(static_cast<int>(i));
  }

  std::ofstream obj(obj_path);
  if (!obj) return false;
  obj << "# PrintSDF surface heatmap\n";
  obj << "mtllib " << mtl_name << "\n";
  obj << std::fixed << std::setprecision(6);
  for (const Vec3& p : mesh.positions) {
    obj << "v " << p.x << ' ' << p.y << ' ' << p.z << '\n';
  }
  for (const auto& entry : buckets) {
    obj << "usemtl " << bucket_name(entry.first, metric) << "\n";
    for (int index : entry.second) {
      const auto& tri = mesh.triangles[static_cast<std::size_t>(index)];
      obj << "f " << tri[0] + 1 << ' ' << tri[1] + 1 << ' ' << tri[2] + 1 << '\n';
    }
  }

  std::ofstream mtl(mtl_path);
  if (!mtl) return false;
  for (const auto& entry : buckets) {
    const Vec3 c = bucket_color(entry.first, metric);
    mtl << "newmtl " << bucket_name(entry.first, metric) << "\n";
    mtl << std::fixed << std::setprecision(4);
    mtl << "Kd " << c.x << ' ' << c.y << ' ' << c.z << "\n";
    mtl << "Ka 0 0 0\nKs 0 0 0\nd 1\nillum 1\n\n";
  }
  return static_cast<bool>(obj) && static_cast<bool>(mtl);
}

struct ScreenVertex {
  float x = 0.0f;
  float y = 0.0f;
  float invz = 0.0f;
  bool ok = false;
  Vec3 color;
};

void fill_rect(std::vector<unsigned char>& rgb, int width, int height, int x0, int y0, int w,
               int h, const Vec3& color) {
  for (int y = std::max(0, y0); y < std::min(height, y0 + h); ++y) {
    for (int x = std::max(0, x0); x < std::min(width, x0 + w); ++x) {
      const std::size_t i = static_cast<std::size_t>((y * width + x) * 3);
      rgb[i + 0] = static_cast<unsigned char>(to_byte(color.x));
      rgb[i + 1] = static_cast<unsigned char>(to_byte(color.y));
      rgb[i + 2] = static_cast<unsigned char>(to_byte(color.z));
    }
  }
}

bool write_bmp_file(const std::string& path, int width, int height,
                    const std::vector<unsigned char>& rgb) {
  if (width <= 0 || height <= 0 ||
      rgb.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3) {
    return false;
  }
  std::ofstream f(path, std::ios::binary);
  if (!f) return false;

  const int row_bytes = width * 3;
  const int padding = (4 - (row_bytes % 4)) % 4;
  const std::uint32_t data_size =
      static_cast<std::uint32_t>((row_bytes + padding) * height);
  const std::uint32_t file_size = 54u + data_size;

  unsigned char header[54] = {};
  header[0] = 'B';
  header[1] = 'M';
  auto put32 = [&header](int offset, std::uint32_t v) {
    header[offset + 0] = static_cast<unsigned char>(v & 0xffu);
    header[offset + 1] = static_cast<unsigned char>((v >> 8) & 0xffu);
    header[offset + 2] = static_cast<unsigned char>((v >> 16) & 0xffu);
    header[offset + 3] = static_cast<unsigned char>((v >> 24) & 0xffu);
  };
  auto put16 = [&header](int offset, std::uint16_t v) {
    header[offset + 0] = static_cast<unsigned char>(v & 0xffu);
    header[offset + 1] = static_cast<unsigned char>((v >> 8) & 0xffu);
  };
  put32(2, file_size);
  put32(10, 54);
  put32(14, 40);
  put32(18, static_cast<std::uint32_t>(width));
  put32(22, static_cast<std::uint32_t>(height));
  put16(26, 1);
  put16(28, 24);
  put32(34, data_size);
  put32(38, 2835);
  put32(42, 2835);

  f.write(reinterpret_cast<const char*>(header), sizeof(header));
  const unsigned char zero[3] = {0, 0, 0};
  for (int y = height - 1; y >= 0; --y) {
    for (int x = 0; x < width; ++x) {
      const std::size_t i = static_cast<std::size_t>((y * width + x) * 3);
      const unsigned char bgr[3] = {rgb[i + 2], rgb[i + 1], rgb[i + 0]};
      f.write(reinterpret_cast<const char*>(bgr), 3);
    }
    if (padding > 0) f.write(reinterpret_cast<const char*>(zero), padding);
  }
  return static_cast<bool>(f);
}

bool write_bmp(const std::string& path, const Mesh& mesh,
               const std::vector<HeatmapVertex>& vertices, int width, int height,
               HeatmapMetric metric) {
  if (mesh.triangles.empty() || mesh.positions.empty()) return false;
  if (vertices.size() != mesh.positions.size()) return false;
  width = std::max(width, 64);
  height = std::max(height, 64);

  Aabb box;
  for (const Vec3& p : mesh.positions) box.expand(p);
  if (!box.valid()) return false;
  const Vec3 center = box.center();
  const float radius = std::max(1e-4f, 0.5f * max_component(box.size()));
  // Overhang defects live on the underside, so preview that metric from below.
  const Vec3 view_dir = (metric == HeatmapMetric::kOverhang) ? Vec3(1.0f, -0.65f, 1.0f)
                                                             : Vec3(1.0f, 0.8f, 1.0f);
  const Vec3 eye = center + normalize(view_dir) * (radius * 3.4f);
  const Vec3 forward = normalize(center - eye);
  Vec3 right = normalize(cross(forward, Vec3(0.0f, 1.0f, 0.0f)));
  if (length(right) < 0.5f) right = normalize(cross(forward, Vec3(1.0f, 0.0f, 0.0f)));
  const Vec3 up = cross(right, forward);
  const float focal = 1.0f / std::tan(20.0f * kPi / 180.0f);
  const float aspect = static_cast<float>(height) / static_cast<float>(width);

  std::vector<ScreenVertex> screen(mesh.positions.size());
  for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
    const Vec3 rel = mesh.positions[i] - eye;
    const float z = dot(rel, forward);
    if (z <= 1e-3f) continue;
    const float ndc_x = dot(rel, right) / z * focal * aspect;
    const float ndc_y = dot(rel, up) / z * focal;
    screen[i].x = (ndc_x * 0.5f + 0.5f) * static_cast<float>(width);
    screen[i].y = (0.5f - ndc_y * 0.5f) * static_cast<float>(height);
    screen[i].invz = 1.0f / z;
    screen[i].color = vertices[i].color;
    screen[i].ok = true;
  }

  std::vector<unsigned char> rgb(static_cast<std::size_t>(width) * height * 3);
  for (int y = 0; y < height; ++y) {
    const float t = static_cast<float>(y) / static_cast<float>(height - 1);
    const Vec3 bg = lerp(Vec3(0.09f, 0.10f, 0.13f), Vec3(0.15f, 0.17f, 0.22f), t);
    for (int x = 0; x < width; ++x) {
      const std::size_t i = static_cast<std::size_t>((y * width + x) * 3);
      rgb[i + 0] = static_cast<unsigned char>(to_byte(bg.x));
      rgb[i + 1] = static_cast<unsigned char>(to_byte(bg.y));
      rgb[i + 2] = static_cast<unsigned char>(to_byte(bg.z));
    }
  }

  std::vector<float> zbuf(static_cast<std::size_t>(width) * height, 0.0f);
  const Vec3 light = normalize(Vec3(0.45f, 0.85f, 0.55f));
  for (const auto& tri : mesh.triangles) {
    const ScreenVertex& a = screen[tri[0]];
    const ScreenVertex& b = screen[tri[1]];
    const ScreenVertex& c = screen[tri[2]];
    if (!a.ok || !b.ok || !c.ok) continue;

    const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    if (std::fabs(area) < 1e-6f) continue;

    const Vec3 p0 = mesh.positions[tri[0]];
    const Vec3 p1 = mesh.positions[tri[1]];
    const Vec3 p2 = mesh.positions[tri[2]];
    const Vec3 face_normal = normalize(cross(p1 - p0, p2 - p0));
    const float shade = 0.68f + 0.32f * std::fabs(dot(face_normal, light));

    const int min_x = std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, c.x}))));
    const int max_x =
        std::min(width - 1, static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}))));
    const int min_y = std::max(0, static_cast<int>(std::floor(std::min({a.y, b.y, c.y}))));
    const int max_y =
        std::min(height - 1, static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}))));

    for (int y = min_y; y <= max_y; ++y) {
      for (int x = min_x; x <= max_x; ++x) {
        const float px = static_cast<float>(x) + 0.5f;
        const float py = static_cast<float>(y) + 0.5f;
        const float w0 = ((b.x - px) * (c.y - py) - (c.x - px) * (b.y - py)) / area;
        const float w1 = ((c.x - px) * (a.y - py) - (a.x - px) * (c.y - py)) / area;
        const float w2 = 1.0f - w0 - w1;
        if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;

        const float invz = w0 * a.invz + w1 * b.invz + w2 * c.invz;
        const std::size_t index = static_cast<std::size_t>(y * width + x);
        if (invz <= zbuf[index]) continue;
        zbuf[index] = invz;

        const Vec3 color = (a.color * w0 + b.color * w1 + c.color * w2) * shade;
        const std::size_t i = index * 3;
        rgb[i + 0] = static_cast<unsigned char>(to_byte(color.x));
        rgb[i + 1] = static_cast<unsigned char>(to_byte(color.y));
        rgb[i + 2] = static_cast<unsigned char>(to_byte(color.z));
      }
    }
  }

  // A small colour bar: eight ramp buckets plus a grey "unknown" block.
  const int bar_x = 24;
  const int bar_y = height - 36;
  const int bar_w = 240;
  const int bar_h = 16;
  fill_rect(rgb, width, height, bar_x - 1, bar_y - 1, bar_w + 2, bar_h + 2,
            Vec3(0.02f, 0.02f, 0.03f));
  for (int i = 0; i < 8; ++i) {
    fill_rect(rgb, width, height, bar_x + i * bar_w / 8, bar_y, bar_w / 8, bar_h,
              ramp_color((static_cast<float>(i) + 0.5f) / 8.0f));
  }
  fill_rect(rgb, width, height, bar_x + bar_w, bar_y, 34, bar_h, Vec3(0.55f, 0.55f, 0.58f));
  return write_bmp_file(path, width, height, rgb);
}

bool write_csv_rows(const std::string& path, const Mesh& mesh,
                    const std::vector<HeatmapVertex>& vertices,
                    const HeatmapOptions& options) {
  if (vertices.size() != mesh.positions.size()) return false;
  std::ofstream f(path);
  if (!f) return false;
  f << "vertex,x,y,z,distance,material,source,nx,ny,nz,normal_exit,normal_resolved,min_exit,"
       "medial_2f,tested,resolved,coverage,status,overhang_deg,overhang_candidate,"
       "feature_radius,value,value_mm,known\n";
  f << std::fixed << std::setprecision(6);
  for (std::size_t i = 0; i < vertices.size(); ++i) {
    const SurfaceAttributes& a = vertices[i].attributes;
    const float value_mm = is_thickness_metric(options.metric)
                               ? vertices[i].value * options.analysis.unit_to_mm
                               : vertices[i].value;
    f << i << ',' << a.position.x << ',' << a.position.y << ',' << a.position.z << ','
      << a.distance << ',' << a.material << ',' << a.source << ',' << a.normal.x << ','
      << a.normal.y << ',' << a.normal.z << ',' << a.thickness.normal_exit << ','
      << (a.thickness.normal_resolved ? 1 : 0) << ',' << a.thickness.min_exit << ','
      << a.thickness.medial_2f << ',' << a.thickness.tested << ',' << a.thickness.resolved << ','
      << a.thickness.coverage << ',' << probe_status_name(a.thickness.status) << ','
      << a.overhang_deg << ',' << (a.overhang_candidate ? 1 : 0) << ','
      << a.local_feature_radius << ',' << vertices[i].value << ',' << value_mm << ','
      << (vertices[i].known ? 1 : 0) << '\n';
  }
  return static_cast<bool>(f);
}

std::string summary_text(const std::string& prefix, const HeatmapSummary& summary,
                         const Mesh& mesh, const std::vector<HeatmapVertex>& vertices,
                         const HeatmapOptions& options) {
  std::ostringstream out;
  out << "PrintSDF surface heatmap\n";
  out << "model: " << prefix << "\n";
  out << "metric: " << heatmap_metric_name(options.metric) << "\n";
  out << std::fixed << std::setprecision(6);
  out << "unit: 1 model unit = " << options.analysis.unit_to_mm << " mm\n";
  out << "vertices: " << summary.vertices << "  triangles: " << summary.triangles << "\n";
  out << "known: " << summary.known << "  unknown: " << summary.unknown << "\n";
  out << "min: " << summary.min_value << "  median: " << summary.median_value
      << "  max: " << summary.max_value << "\n";
  out << "mean coverage: " << summary.mean_coverage << "\n";
  if (is_thickness_metric(options.metric)) {
    const float denom = summary.known_area > 0.0f ? summary.known_area : 1.0f;
    out << "thin threshold: " << options.thin_threshold << " model units\n";
    out << "area below threshold: " << summary.below_threshold_area << " / " << denom << " = "
        << 100.0f * summary.below_threshold_area / denom << "%\n";
  } else if (options.metric == HeatmapMetric::kOverhang) {
    const float denom = summary.total_area > 0.0f ? summary.total_area : 1.0f;
    out << "support-candidate area: " << summary.below_threshold_area << " / " << denom << " = "
        << 100.0f * summary.below_threshold_area / denom << "%\n";
    out << "note: these are geometric candidates, not confirmed slicer supports.\n";
  } else {
    std::map<int, int> counts;
    for (const auto& v : vertices) {
      if (v.known) ++counts[static_cast<int>(v.value)];
    }
    out << "materials:";
    for (const auto& entry : counts) out << " [" << entry.first << ": " << entry.second << "]";
    out << "\n";
  }
  out << "\nColours: blue = thick / up-facing, red = thin / down-facing, grey = unknown.\n";
  out << "Files: " << prefix << ".ply (vertex colours), " << prefix << ".obj/.mtl (face colours),\n";
  out << "       " << prefix << ".bmp (preview), " << prefix << ".csv (all per-vertex values).\n";
  out << "Open the PLY in MeshLab or Blender; open the BMP/HTML for a quick look.\n";
  (void)mesh;
  return out.str();
}

bool write_summary(const std::string& path, const HeatmapSummary& summary, const Mesh& mesh,
                   const std::vector<HeatmapVertex>& vertices, const HeatmapOptions& options,
                   const std::string& prefix) {
  std::ofstream f(path);
  if (!f) return false;
  f << summary_text(prefix, summary, mesh, vertices, options);
  return static_cast<bool>(f);
}

bool write_html(const std::string& path, const std::string& stem, const HeatmapSummary& summary,
                const Mesh& mesh, const std::vector<HeatmapVertex>& vertices,
                const HeatmapOptions& options, const std::string& prefix) {
  std::ofstream f(path);
  if (!f) return false;
  const std::string title = "PrintSDF heatmap - " + stem;
  f << "<!doctype html>\n<html lang=\"en\"><head><meta charset=\"utf-8\">\n";
  f << "<title>" << html_escape(title) << "</title>\n";
  f << "<style>"
       "body{background:#14161c;color:#e8e8ee;font-family:Segoe UI,Arial,sans-serif;"
       "margin:32px;line-height:1.45}"
       "h1{font-weight:600;font-size:24px}pre{background:#1d2028;padding:16px;"
       "border-radius:8px;white-space:pre-wrap}a{color:#7fb2ff}"
       "img{max-width:100%;border-radius:8px;border:1px solid #2b2f3a}"
       "</style></head><body>\n";
  f << "<h1>" << html_escape(title) << "</h1>\n";
  f << "<p>Colours: blue = thick / up-facing, red = thin / down-facing, grey = unknown.";
  if (options.metric == HeatmapMetric::kOverhang) {
    f << " Overhang colours are geometric candidates, not confirmed slicer supports.";
  }
  f << "</p>\n";
  f << "<img src=\"" << html_escape(stem) << ".bmp\" alt=\"heatmap preview\">\n";
  f << "<pre>" << html_escape(summary_text(prefix, summary, mesh, vertices, options))
    << "</pre>\n";
  f << "<p>3D model: <a href=\"" << html_escape(stem) << ".ply\">PLY</a> | <a href=\""
    << html_escape(stem) << ".obj\">OBJ</a> | <a href=\"" << html_escape(stem)
    << "_summary.txt\">summary</a> | <a href=\"" << html_escape(stem) << ".csv\">CSV</a></p>\n";
  f << "<p>Open the PLY in MeshLab or Blender. The OBJ uses per-face colours (OBJ + MTL).</p>\n";
  f << "</body></html>\n";
  return static_cast<bool>(f);
}

}  // namespace

bool write_heatmap_csv(const std::string& path, const Mesh& mesh,
                       const std::vector<HeatmapVertex>& vertices,
                       const HeatmapOptions& options) {
  return write_csv_rows(path, mesh, vertices, options);
}

const char* heatmap_metric_name(HeatmapMetric metric) {
  switch (metric) {
    case HeatmapMetric::kThicknessMedial:
      return "medial-2f";
    case HeatmapMetric::kThicknessNormal:
      return "normal-exit";
    case HeatmapMetric::kThicknessExit:
      return "min-exit";
    case HeatmapMetric::kOverhang:
      return "overhang-degrees";
    case HeatmapMetric::kMaterial:
      return "material-id";
  }
  return "unknown";
}

std::vector<HeatmapVertex> evaluate_mesh_heatmap(const SdfNode& node, const Mesh& mesh,
                                                 const HeatmapOptions& options) {
  std::vector<HeatmapVertex> out(mesh.positions.size());
  std::vector<float> values;
  values.reserve(out.size());

  for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
    out[i].attributes = analyse_surface(node, mesh.positions[i], options.analysis);
    out[i].value = vertex_value(out[i].attributes, options.metric);
    out[i].known = vertex_known(out[i].attributes, options.metric);
    if (out[i].known && options.metric != HeatmapMetric::kMaterial) {
      values.push_back(out[i].value);
    }
  }

  // Use an absolute 0..max scale for thickness, so a solid body reads blue rather than
  // "middle of its own range". A thin threshold is the pass/fail overlay.
  const float lo = 0.0f;
  float hi = 1.0f;
  if (!values.empty()) {
    hi = *std::max_element(values.begin(), values.end());
    if (hi < 1e-6f) hi = 1e-6f;
  }

  for (auto& v : out) {
    if (!v.known) {
      v.color = Vec3(0.55f, 0.55f, 0.58f);
      v.color_t = 0.0f;
      continue;
    }
    if (options.metric == HeatmapMetric::kMaterial) {
      v.color = material_color(static_cast<int>(v.value));
      v.color_t = 0.0f;
      continue;
    }
    if (options.metric == HeatmapMetric::kOverhang) {
      v.color_t = clamp01(v.value / 180.0f);
      v.color = ramp_color(v.color_t);
      continue;
    }
    const float t = hi > lo ? clamp01((v.value - lo) / (hi - lo)) : 0.5f;
    v.color_t = 1.0f - t;  // thin = red
    if (options.thin_threshold > 0.0f && v.value < options.thin_threshold) {
      v.color = Vec3(0.92f, 0.08f, 0.08f);
      v.color_t = 1.0f;
    } else {
      v.color = ramp_color(v.color_t);
    }
  }
  return out;
}

HeatmapSummary summarise_heatmap(const Mesh& mesh, const std::vector<HeatmapVertex>& vertices,
                                 const HeatmapOptions& options) {
  HeatmapSummary out;
  out.vertices = static_cast<int>(vertices.size());
  out.triangles = static_cast<int>(mesh.triangles.size());

  std::vector<float> values;
  values.reserve(vertices.size());
  float coverage_sum = 0.0f;
  for (const auto& v : vertices) {
    coverage_sum += v.attributes.thickness.coverage;
    if (v.known) {
      ++out.known;
      values.push_back(v.value);
    } else {
      ++out.unknown;
    }
  }
  out.mean_coverage =
      vertices.empty() ? 0.0f : coverage_sum / static_cast<float>(vertices.size());
  if (!values.empty()) {
    std::sort(values.begin(), values.end());
    out.min_value = values.front();
    out.max_value = values.back();
    out.median_value = values[values.size() / 2];
  }

  for (const auto& tri : mesh.triangles) {
    const HeatmapVertex& a = vertices[tri[0]];
    const HeatmapVertex& b = vertices[tri[1]];
    const HeatmapVertex& c = vertices[tri[2]];
    const Vec3 p0 = mesh.positions[tri[0]];
    const Vec3 p1 = mesh.positions[tri[1]];
    const Vec3 p2 = mesh.positions[tri[2]];
    const float area = 0.5f * length(cross(p1 - p0, p2 - p0));
    out.total_area += area;
    if (!a.known || !b.known || !c.known) continue;
    out.known_area += area;
    if (options.metric == HeatmapMetric::kOverhang) {
      if (a.attributes.overhang_candidate && b.attributes.overhang_candidate &&
          c.attributes.overhang_candidate) {
        out.below_threshold_area += area;
      }
    } else if (is_thickness_metric(options.metric) && options.thin_threshold > 0.0f) {
      const float average = (a.value + b.value + c.value) / 3.0f;
      if (average < options.thin_threshold) out.below_threshold_area += area;
    }
  }
  return out;
}

bool write_heatmap_bundle(const std::string& prefix, const Mesh& mesh,
                          const std::vector<HeatmapVertex>& vertices,
                          const HeatmapSummary& summary, const HeatmapOptions& options) {
  const std::filesystem::path path(prefix);
  const std::filesystem::path parent = path.parent_path();
  if (!parent.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(parent, ec);
  }
  const std::string stem = path.filename().string();
  const std::string base = path.string();
  const std::string obj_path = base + ".obj";
  const std::string mtl_path = base + ".mtl";
  const std::string mtl_name = std::filesystem::path(mtl_path).filename().string();

  const bool ok_ply = write_ply(base + ".ply", mesh, vertices);
  const bool ok_obj = write_obj_mtl(obj_path, mtl_path, mtl_name, mesh, vertices, options.metric);
  const bool ok_bmp =
      write_bmp(base + ".bmp", mesh, vertices, options.width, options.height, options.metric);
  const bool ok_csv = write_heatmap_csv(base + ".csv", mesh, vertices, options);
  const bool ok_summary =
      write_summary(base + "_summary.txt", summary, mesh, vertices, options, prefix);
  const bool ok_html =
      write_html(base + ".html", stem, summary, mesh, vertices, options, prefix);
  return ok_ply && ok_obj && ok_bmp && ok_csv && ok_summary && ok_html;
}

}  // namespace printsdf
