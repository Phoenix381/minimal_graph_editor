// Редактор графов — простой редактор схем с экспортом в A4.
// Один файл, FLTK 1.4, все координаты в миллиметрах.
//
// Экран, PNG 300 DPI и SVG используют одну функцию отрисовки drawScene().
// Сборка Linux: ./build.sh; Windows (x64/x86): build-win.cmd (Visual Studio).

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#endif

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Widget.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Value_Input.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Light_Button.H>
#include <FL/Fl_Color_Chooser.H>
#include <FL/Fl_Printer.H>
#include <FL/Fl_SVG_File_Surface.H>
#include <FL/Fl_Preferences.H>
#include <FL/platform.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_RGB_Image.H>
#include <FL/Fl_PNG_Image.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/Fl_File_Chooser.H>
#include <FL/fl_draw.H>
#include <FL/fl_ask.H>
#include <FL/fl_utf8.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// ---------------------------------------------------------------- модель

static const double PAGE_W_MM = 297.0;   // A4 landscape
static const double PAGE_H_MM = 210.0;
static const double MM_PER_IN = 25.4;

struct Style {
  std::string fontFamily;      // пусто = системный шрифт по умолчанию
  float fontPt     = 12.0f;    // номер внутри узла
  float edgeFontPt = 9.0f;     // подписи связей
  float nodeD      = 18.0f;    // диаметр узла, мм
  float lineWidth  = 0.4f;     // толщина линий, мм
  bool  arrow      = true;
  bool  grid       = true;
  bool  snap       = true;
  float gridMm     = 5.0f;
  Fl_Color colText   = fl_rgb_color(0x00, 0x00, 0x00);
  Fl_Color colFill   = fl_rgb_color(0xFF, 0xFF, 0xFF);
  Fl_Color colBorder = fl_rgb_color(0x33, 0x33, 0x33);
  Fl_Color colEdge   = fl_rgb_color(0x22, 0x22, 0x22);
  Fl_Color colPage   = fl_rgb_color(0xFF, 0xFF, 0xFF);
};

struct Node {
  int id = 0;
  float cx = 0, cy = 0;   // центр, мм
  float d = 18;           // диаметр, мм
  int number = 1;         // номер внутри
};

struct Edge {
  int id = 0;
  int from = 0, to = 0;
  std::string label;
};

struct Graph {
  std::vector<Node> nodes;
  std::vector<Edge> edges;
  Style style;
  int nextId = 1;
};

// Состояние приложения.
struct App {
  Graph g;
  std::string path;
  bool dirty = false;
  int selKind = 0;   // 0 нет, 1 узел, 2 связь
  int selId = 0;
  std::vector<Graph> undo, redo;
};

static App app;

static bool sameStyle(const Style& a, const Style& b) {
  return a.fontFamily == b.fontFamily && a.fontPt == b.fontPt &&
         a.edgeFontPt == b.edgeFontPt && a.nodeD == b.nodeD &&
         a.lineWidth == b.lineWidth && a.arrow == b.arrow &&
         a.grid == b.grid && a.snap == b.snap && a.gridMm == b.gridMm &&
         a.colText == b.colText && a.colFill == b.colFill &&
         a.colBorder == b.colBorder && a.colEdge == b.colEdge && a.colPage == b.colPage;
}

class Canvas;
static Canvas* canvas = nullptr;
static Fl_Double_Window* win = nullptr;
static Fl_Box* status = nullptr;
static Fl_Menu_Bar* menuBar = nullptr;
static Fl_Light_Button* linkBtn = nullptr;

static const int MENU_H = 26;
static const int TOOLBAR_H = 34;
static const int STATUS_H = 24;

// Объявления функций, определённых ниже.
static void updateTitle();
static void pushUndo();
static void markDirty();
static void editNodeNumber(int id);
static void editEdgeLabel(int id);
static void createNodeAt(double mmx, double mmy);
static bool createEdge(int from, int to);
static void deleteSelected();
static void doUndo();
static void doRedo();

// ---------------------------------------------------------------- утилиты

static const Node* findNode(const Graph& g, int id) {
  for (const Node& n : g.nodes)
    if (n.id == id) return &n;
  return nullptr;
}

static Node* findNode(Graph& g, int id) {
  for (Node& n : g.nodes)
    if (n.id == id) return &n;
  return nullptr;
}

static double distToSegment(double px, double py, double x1, double y1,
                            double x2, double y2) {
  double dx = x2 - x1, dy = y2 - y1;
  double len2 = dx * dx + dy * dy;
  double t = len2 > 1e-9 ? ((px - x1) * dx + (py - y1) * dy) / len2 : 0;
  t = std::max(0.0, std::min(1.0, t));
  double ex = x1 + t * dx - px, ey = y1 + t * dy - py;
  return std::sqrt(ex * ex + ey * ey);
}

static Fl_Font fontFromName(const std::string& family) {
  if (family.empty()) return FL_HELVETICA;
  int count = Fl::set_fonts(nullptr);
  for (int i = 0; i < count; i++) {
    int attrs = 0;
    const char* name = Fl::get_font_name((Fl_Font)i, &attrs);
    if (name && family == name) return (Fl_Font)i;
  }
  return FL_HELVETICA;
}

// Отрезок связи между границами кругов. false — узлы перекрываются.
static bool edgeSegment(const Graph& g, const Edge& e,
                        double& x1, double& y1, double& x2, double& y2) {
  const Node* a = findNode(g, e.from);
  const Node* b = findNode(g, e.to);
  if (!a || !b || a == b) return false;
  double dx = b->cx - a->cx, dy = b->cy - a->cy;
  double len = std::sqrt(dx * dx + dy * dy);
  double ra = a->d / 2, rb = b->d / 2;
  if (len <= ra + rb + 0.05) return false;
  double ux = dx / len, uy = dy / len;
  x1 = a->cx + ux * ra;
  y1 = a->cy + uy * ra;
  x2 = b->cx - ux * rb;
  y2 = b->cy - uy * rb;
  return true;
}

// Верхний узел под точкой (мм). 0 — ничего.
static int hitNodeId(const Graph& g, double x, double y) {
  for (auto it = g.nodes.rbegin(); it != g.nodes.rend(); ++it) {
    double dx = x - it->cx, dy = y - it->cy, r = it->d / 2;
    if (dx * dx + dy * dy <= r * r) return it->id;
  }
  return 0;
}

static bool nearNodeBorder(const Node& n, double x, double y, double tol) {
  double dx = x - n.cx, dy = y - n.cy;
  double dist = std::sqrt(dx * dx + dy * dy);
  double r = n.d / 2;
  return dist <= r && r - dist < tol;
}

// Связь под точкой: расстояние до отрезка между границами кругов.
static int hitEdgeId(const Graph& g, double x, double y, double tol) {
  for (auto it = g.edges.rbegin(); it != g.edges.rend(); ++it) {
    double x1, y1, x2, y2;
    if (!edgeSegment(g, *it, x1, y1, x2, y2)) continue;
    if (distToSegment(x, y, x1, y1, x2, y2) < tol) return it->id;
  }
  return 0;
}

static bool edgeExists(const Graph& g, int from, int to) {
  for (const Edge& e : g.edges)
    if (e.from == from && e.to == to) return true;
  return false;
}

static bool numberUsed(const Graph& g, int num, int exceptId) {
  for (const Node& n : g.nodes)
    if (n.id != exceptId && n.number == num) return true;
  return false;
}

// Наименьший свободный номер.
static int nextNodeNumber(const Graph& g) {
  for (int n = 1;; ++n)
    if (!numberUsed(g, n, 0)) return n;
}

static double snapMm(double v, const Style& st) {
  if (!st.snap || st.gridMm <= 0.01f) return v;
  return std::round(v / st.gridMm) * st.gridMm;
}

// ---------------------------------------------------------------- рендер

// Единая функция для экрана и экспорта.
// upm — пикселей на миллиметр, ox/oy — положение листа на поверхности.
static void drawScene(const Graph& g, double upm, double ox, double oy,
                      bool forExport, int selKind, int selId) {
  const Style& st = g.style;

  auto X = [&](double mm) { return ox + mm * upm; };
  auto Y = [&](double mm) { return oy + mm * upm; };
  auto mm = [&](double v) { return v * upm; };

  // Тень листа (только на экране).
  if (!forExport) {
    fl_color(fl_rgb_color(40, 42, 46));
    fl_rectf((int)X(0) + 6, (int)Y(0) + 6, (int)mm(PAGE_W_MM), (int)mm(PAGE_H_MM));
  }

  // Лист.
  fl_color(st.colPage);
  fl_rectf((int)X(0), (int)Y(0), (int)mm(PAGE_W_MM), (int)mm(PAGE_H_MM));

  // Всё содержимое листа обрезаем по его границам.
  fl_push_clip((int)X(0), (int)Y(0), (int)mm(PAGE_W_MM), (int)mm(PAGE_H_MM));

  // Сетка «в клетку» (только на экране): 5 мм, каждая 5-я линия темнее.
  if (st.grid && !forExport && st.gridMm > 0.01f) {
    const double step = mm(st.gridMm);
    const int cols = (int)(PAGE_W_MM / st.gridMm);
    const int rows = (int)(PAGE_H_MM / st.gridMm);

    if (step >= 2.5) {
      fl_color(fl_rgb_color(226, 229, 233));
      for (int i = 1; i < cols; i++) {
        if (i % 5 == 0) continue;
        fl_yxline((int)X(i * st.gridMm), (int)Y(0), (int)Y(PAGE_H_MM));
      }
      for (int j = 1; j < rows; j++) {
        if (j % 5 == 0) continue;
        fl_xyline((int)X(0), (int)Y(j * st.gridMm), (int)X(PAGE_W_MM));
      }
    }
    if (step * 5 >= 2.5) {
      fl_color(fl_rgb_color(205, 210, 217));
      for (int i = 5; i < cols; i += 5)
        fl_yxline((int)X(i * st.gridMm), (int)Y(0), (int)Y(PAGE_H_MM));
      for (int j = 5; j < rows; j += 5)
        fl_xyline((int)X(0), (int)Y(j * st.gridMm), (int)X(PAGE_W_MM));
    }

    fl_color(fl_rgb_color(196, 201, 208));
    fl_rect((int)X(0), (int)Y(0), (int)mm(PAGE_W_MM), (int)mm(PAGE_H_MM));
  }

  const int linePx = std::max(1, (int)std::lround(mm(st.lineWidth)));
  const Fl_Font family = fontFromName(st.fontFamily);

  // --- связи
  for (const Edge& e : g.edges) {
    double x1, y1, x2, y2;
    if (!edgeSegment(g, e, x1, y1, x2, y2)) continue;

    bool selected = (selKind == 2 && selId == e.id);
    fl_color(st.colEdge);
    fl_line_style(FL_SOLID, selected ? linePx + 2 : linePx);
    fl_line((int)X(x1), (int)Y(y1), (int)X(x2), (int)Y(y2));

    double dx = x2 - x1, dy = y2 - y1;
    double len = std::sqrt(dx * dx + dy * dy);
    if (st.arrow && len > 1e-6) {
      double ux = dx / len, uy = dy / len;
      double al = 2.6, aw = 1.5;   // мм
      double px = -uy, py = ux;
      fl_polygon((int)X(x2), (int)Y(y2),
                 (int)X(x2 - ux * al + px * aw), (int)Y(y2 - uy * al + py * aw),
                 (int)X(x2 - ux * al - px * aw), (int)Y(y2 - uy * al - py * aw));
    }
    fl_line_style(0);

    // Подпись на середине с подложкой цвета листа.
    if (!e.label.empty()) {
      fl_font(family, std::max(1, (int)std::lround(st.edgeFontPt * MM_PER_IN / 72.0 * upm)));
      int tw = 0, th = 0;
      fl_measure(e.label.c_str(), tw, th, 0);
      double mx = X((x1 + x2) / 2), my = Y((y1 + y2) / 2);
      double pad = mm(0.8);
      fl_color(st.colPage);
      fl_rectf((int)(mx - tw / 2.0 - pad), (int)(my - th / 2.0 - pad),
               (int)(tw + 2 * pad), (int)(th + 2 * pad));
      fl_color(st.colText);
      fl_draw(e.label.c_str(), (int)(mx - tw / 2.0), (int)(my - th / 2.0), tw, th,
              FL_ALIGN_CENTER);
    }
  }

  // --- узлы: круги с номером
  fl_font(family, std::max(1, (int)std::lround(st.fontPt * MM_PER_IN / 72.0 * upm)));
  for (const Node& n : g.nodes) {
    int r = std::max(1, (int)std::lround(mm(n.d / 2)));
    int cx = (int)X(n.cx), cy = (int)Y(n.cy);

    fl_color(st.colFill);
    fl_pie(cx - r, cy - r, 2 * r, 2 * r, 0, 360);
    fl_color(st.colBorder);
    fl_line_style(FL_SOLID, linePx);
    fl_circle(cx, cy, r);
    fl_line_style(0);

    std::string num = std::to_string(n.number);
    fl_color(st.colText);
    fl_draw(num.c_str(), cx - r, cy - r, 2 * r, 2 * r, FL_ALIGN_CENTER);

    if (selKind == 1 && selId == n.id) {
      fl_color(fl_rgb_color(0, 120, 215));
      fl_line_style(FL_DASH, std::max(1, linePx));
      fl_circle(cx, cy, r + 3);
      fl_line_style(0);
    }
  }

  fl_pop_clip();
}

// ---------------------------------------------------------------- вид

struct View {
  double zoom = 1.0;
  double ox = 0, oy = 0;   // левый верхний угол листа в координатах канваса
};

static double screenUpm(const View& v) { return 96.0 / MM_PER_IN * v.zoom; }

// ---------------------------------------------------------------- канвас

class Canvas : public Fl_Widget {
 public:
  enum DragMode { DRAG_NONE, DRAG_PAN, DRAG_NODE, DRAG_EDGE };

  View view;
  DragMode drag = DRAG_NONE;
  int panX = 0, panY = 0;
  int dragNode = 0;
  double dragOffX = 0, dragOffY = 0;
  bool moved = false;
  int edgeFrom = 0;
  double edgeX = 0, edgeY = 0;   // текущий конец резинки, мм
  int hoverNode = 0;
  bool autoFit = true;           // держать лист вписанным до первого зума/панорамы
  bool linkMode = false;         // режим «Связь»
  int linkFrom = 0;              // выбранный первый узел

  Canvas(int x, int y, int w, int h) : Fl_Widget(x, y, w, h, nullptr) {
    box(FL_NO_BOX);
    color(fl_rgb_color(88, 92, 98));
  }

  double mmX(int sx) const { return (sx - x() - view.ox) / screenUpm(view); }
  double mmY(int sy) const { return (sy - y() - view.oy) / screenUpm(view); }

  void draw() override {
    fl_color(color());
    fl_rectf(x(), y(), w(), h());
    fl_push_clip(x(), y(), w(), h());
    drawScene(app.g, screenUpm(view), x() + view.ox, y() + view.oy,
              false, app.selKind, app.selId);

    const double upm = screenUpm(view);
    auto SX = [&](double m) { return x() + view.ox + m * upm; };
    auto SY = [&](double m) { return y() + view.oy + m * upm; };

    // Подсветка узла-цели при создании связи.
    if (drag == DRAG_EDGE && hoverNode) {
      const Node* n = findNode(app.g, hoverNode);
      if (n) {
        fl_color(fl_rgb_color(0, 120, 215));
        fl_line_style(FL_DASH, 2);
        fl_circle(SX(n->cx), SY(n->cy), n->d / 2 * upm + 3);
        fl_line_style(0);
      }
    }

    // Резинка новой связи.
    if (drag == DRAG_EDGE) {
      const Node* a = findNode(app.g, edgeFrom);
      if (a) {
        double dx = edgeX - a->cx, dy = edgeY - a->cy;
        double len = std::sqrt(dx * dx + dy * dy);
        double bx = a->cx, by = a->cy;
        if (len > 1e-9) {
          bx += dx / len * (a->d / 2);
          by += dy / len * (a->d / 2);
        }
        double x1 = SX(bx), y1 = SY(by), x2 = SX(edgeX), y2 = SY(edgeY);
        fl_color(fl_rgb_color(0, 120, 215));
        fl_line_style(FL_DASH, 2);
        fl_line((int)x1, (int)y1, (int)x2, (int)y2);
        dx = x2 - x1; dy = y2 - y1;
        len = std::sqrt(dx * dx + dy * dy);
        if (len > 8) {
          double ux = dx / len, uy = dy / len, al = 11, aw = 5;
          fl_polygon((int)x2, (int)y2,
                     (int)(x2 - ux * al - uy * aw), (int)(y2 - uy * al + ux * aw),
                     (int)(x2 - ux * al + uy * aw), (int)(y2 - uy * al - ux * aw));
        }
        fl_line_style(0);
      }
    }

    fl_pop_clip();
  }

  void fit() {
    double margin = 28;
    double pw = PAGE_W_MM * 96.0 / MM_PER_IN;
    double ph = PAGE_H_MM * 96.0 / MM_PER_IN;
    double zx = (w() - 2 * margin) / pw;
    double zy = (h() - 2 * margin) / ph;
    view.zoom = std::max(0.05, std::min(zx, zy));
    view.ox = (w() - pw * view.zoom) / 2;
    view.oy = (h() - ph * view.zoom) / 2;
    autoFit = true;
    redraw();
  }

  void zoomAt(int sx, int sy, double factor) {
    autoFit = false;
    double px = sx - x(), py = sy - y();
    double upm0 = screenUpm(view);
    double mmx = (px - view.ox) / upm0;
    double mmy = (py - view.oy) / upm0;
    double z = std::max(0.1, std::min(8.0, view.zoom * factor));
    view.zoom = z;
    double upm1 = screenUpm(view);
    view.ox = px - mmx * upm1;
    view.oy = py - mmy * upm1;
    redraw();
  }

  void actualSize() {
    autoFit = false;
    double upm = 96.0 / MM_PER_IN;
    view.zoom = 1.0;
    view.ox = (w() - PAGE_W_MM * upm) / 2;
    view.oy = (h() - PAGE_H_MM * upm) / 2;
    redraw();
  }

  int handle(int e) override {
    switch (e) {
      case FL_PUSH:
        if (Fl::event_button() == FL_LEFT_MOUSE) return onPush();
        break;
      case FL_DRAG:
        return onDrag();
      case FL_RELEASE:
        if (Fl::event_button() == FL_LEFT_MOUSE) return onRelease();
        break;
      case FL_MOUSEWHEEL: {
        int dy = Fl::event_dy();
        if (dy != 0) {
          zoomAt(Fl::event_x(), Fl::event_y(), std::pow(1.15, dy));
          updateStatus();
          return 1;
        }
        break;
      }
      case FL_KEYDOWN: {
        int key = Fl::event_key();
        int st = Fl::event_state();
        if (key == '0' && (st & FL_CTRL)) { fit(); updateStatus(); return 1; }
        if (key == '+' || key == '=') { zoomAt(x() + w() / 2, y() + h() / 2, 1.2); updateStatus(); return 1; }
        if (key == '-') { zoomAt(x() + w() / 2, y() + h() / 2, 1 / 1.2); updateStatus(); return 1; }
        if (key == FL_Delete || key == FL_BackSpace) { deleteSelected(); return 1; }
        if (key == FL_Escape) {
          drag = DRAG_NONE;
          hoverNode = 0;
          linkFrom = 0;
          if (linkMode) {
            linkMode = false;
            if (linkBtn) { linkBtn->value(0); linkBtn->redraw(); }
          }
          app.selKind = app.selId = 0;
          updateStatus();
          redraw();
          return 1;
        }
        if (key == 'l' || key == 'L') {
          linkMode = !linkMode;
          linkFrom = 0;
          drag = DRAG_NONE;
          if (linkBtn) { linkBtn->value(linkMode ? 1 : 0); linkBtn->redraw(); }
          updateStatus();
          redraw();
          return 1;
        }
        if ((st & FL_CTRL) && (key == 'z' || key == 'Z')) { doUndo(); return 1; }
        if ((st & FL_CTRL) && (key == 'y' || key == 'Y')) { doRedo(); return 1; }
        break;
      }
      case FL_FOCUS:
      case FL_UNFOCUS:
        return 1;
    }
    return Fl_Widget::handle(e);
  }

  int onPush() {
    take_focus();
    double mx = mmX(Fl::event_x()), my = mmY(Fl::event_y());
    bool dbl = Fl::event_clicks() > 0;
    double upm = screenUpm(view);
    int nid = hitNodeId(app.g, mx, my);

    if (linkMode) {
      if (nid) {
        app.selKind = 1;
        app.selId = nid;
        if (dbl) {
          linkFrom = 0;
          drag = DRAG_NONE;
          updateStatus();
          redraw();
          editNodeNumber(nid);
          return 1;
        }
        if (linkFrom && linkFrom != nid) {
          createEdge(linkFrom, nid);
          linkFrom = 0;
          drag = DRAG_NONE;
        } else if (linkFrom == nid) {
          linkFrom = 0;       // повторный клик по тому же узлу — отмена
          drag = DRAG_NONE;
        } else {
          linkFrom = nid;     // первый узел выбран
          drag = DRAG_EDGE;
          edgeFrom = nid;
          edgeX = mx;
          edgeY = my;
          hoverNode = 0;
        }
        updateStatus();
        redraw();
        return 1;
      }

      int eid = hitEdgeId(app.g, mx, my, std::max(1.2, 5.0 / upm));
      if (eid) {
        app.selKind = 2;
        app.selId = eid;
        linkFrom = 0;
        drag = DRAG_NONE;
        if (dbl) editEdgeLabel(eid);
        updateStatus();
        redraw();
        return 1;
      }

      linkFrom = 0;
      drag = DRAG_NONE;
      if (dbl) return 1;      // в режиме связи новый узел не создаём
      drag = DRAG_PAN;
      panX = Fl::event_x();
      panY = Fl::event_y();
      updateStatus();
      redraw();
      return 1;
    }

    if (nid) {
      app.selKind = 1;
      app.selId = nid;
      if (dbl) {
        redraw();
        editNodeNumber(nid);
        return 1;
      }
      const Node* n = findNode(app.g, nid);
      if (n && nearNodeBorder(*n, mx, my, std::max(2.0, 7.0 / upm))) {
        drag = DRAG_EDGE;
        edgeFrom = nid;
        edgeX = mx;
        edgeY = my;
      } else {
        drag = DRAG_NODE;
        dragNode = nid;
        dragOffX = mx - n->cx;
        dragOffY = my - n->cy;
        moved = false;
      }
      redraw();
      return 1;
    }

    int eid = hitEdgeId(app.g, mx, my, std::max(1.2, 5.0 / upm));
    if (eid) {
      app.selKind = 2;
      app.selId = eid;
      if (dbl) editEdgeLabel(eid);
      redraw();
      return 1;
    }

    app.selKind = app.selId = 0;
    if (dbl) {
      createNodeAt(mx, my);
      return 1;
    }
    drag = DRAG_PAN;
    panX = Fl::event_x();
    panY = Fl::event_y();
    redraw();
    return 1;
  }

  int onDrag() {
    double mx = mmX(Fl::event_x()), my = mmY(Fl::event_y());

    if (drag == DRAG_PAN) {
      autoFit = false;
      view.ox += Fl::event_x() - panX;
      view.oy += Fl::event_y() - panY;
      panX = Fl::event_x();
      panY = Fl::event_y();
      redraw();
      return 1;
    }
    if (drag == DRAG_NODE) {
      Node* n = findNode(app.g, dragNode);
      if (!n) { drag = DRAG_NONE; return 1; }
      if (!moved) { pushUndo(); moved = true; }
      double r = n->d / 2;
      double nx = snapMm(mx - dragOffX, app.g.style);
      double ny = snapMm(my - dragOffY, app.g.style);
      n->cx = (float)std::max(r, std::min(PAGE_W_MM - r, nx));
      n->cy = (float)std::max(r, std::min(PAGE_H_MM - r, ny));
      markDirty();
      redraw();
      return 1;
    }
    if (drag == DRAG_EDGE) {
      edgeX = mx;
      edgeY = my;
      hoverNode = hitNodeId(app.g, mx, my);
      if (hoverNode == edgeFrom) hoverNode = 0;
      redraw();
      return 1;
    }
    return 0;
  }

  int onRelease() {
    double mx = mmX(Fl::event_x()), my = mmY(Fl::event_y());

    if (drag == DRAG_EDGE) {
      int target = hitNodeId(app.g, mx, my);
      if (linkMode) {
        if (target && target != edgeFrom) {
          createEdge(edgeFrom, target);
          linkFrom = 0;
        } else if (target == edgeFrom) {
          linkFrom = edgeFrom;   // был клик, а не перетаскивание — ждём второй узел
        } else {
          linkFrom = 0;          // увели в пустоту — отмена
        }
      } else if (target && target != edgeFrom) {
        createEdge(edgeFrom, target);
      }
      drag = DRAG_NONE;
      hoverNode = 0;
      updateStatus();
      redraw();
      return 1;
    }
    if (drag != DRAG_NONE) {
      drag = DRAG_NONE;
      redraw();
      return 1;
    }
    return 0;
  }

  void resize(int X, int Y, int W, int H) override {
    bool changed = (W != w() || H != h());
    Fl_Widget::resize(X, Y, W, H);
    if (!changed || W < 50 || H < 50) return;
    // Пока масштаб не трогали вручную, лист подстраивается под размер окна.
    if (autoFit) fit();
    else redraw();
  }

  static void updateStatus();
};

// Окно само раскладывает меню, панель, канвас и статус при изменении размера.
class MainWindow : public Fl_Double_Window {
 public:
  MainWindow(int w, int h, const char* t) : Fl_Double_Window(w, h, t) {}

  void layout(int W, int H) {
    if (menuBar) menuBar->resize(0, 0, W, MENU_H);
    if (canvas) {
      int ch = std::max(1, H - MENU_H - TOOLBAR_H - STATUS_H);
      canvas->resize(0, MENU_H + TOOLBAR_H, W, ch);
    }
    if (status) status->resize(0, H - STATUS_H, W, STATUS_H);
  }

  void resize(int X, int Y, int W, int H) override {
    Fl_Double_Window::resize(X, Y, W, H);
    layout(W, H);
    redraw();
  }
};

// ---------------------------------------------------------------- диалоги и действия

static void centerOnMain(Fl_Window& d) {
  if (!::win) return;
  d.position(::win->x() + (::win->w() - d.w()) / 2,
             ::win->y() + (::win->h() - d.h()) / 2);
}

// Небольшое модальное окно ввода одной строки.
class TextDialog {
 public:
  Fl_Window win;
  Fl_Input* input = nullptr;
  bool accepted = false;

  TextDialog(const char* title, const std::string& value)
      : win(420, 110, title) {
    win.set_modal();
    input = new Fl_Input(10, 10, 400, 28);
    input->value(value.c_str());
    input->when(FL_WHEN_ENTER_KEY);
    input->callback(okCB, this);
    Fl_Button* ok = new Fl_Button(230, 60, 85, 28, "ОК");
    ok->callback(okCB, this);
    Fl_Button* cancel = new Fl_Button(325, 60, 85, 28, "Отмена");
    cancel->callback(cancelCB, this);
    win.callback(cancelCB, this);
    win.end();
    centerOnMain(win);
  }

  static void okCB(Fl_Widget*, void* v) {
    TextDialog* d = (TextDialog*)v;
    d->accepted = true;
    d->win.hide();
  }
  static void cancelCB(Fl_Widget*, void* v) {
    ((TextDialog*)v)->win.hide();
  }

  bool run(std::string& value) {
    win.show();
    input->take_focus();
    while (win.shown()) Fl::wait();
    if (!accepted) return false;
    value = input->value();
    return true;
  }
};

static void pushUndo() {
  app.undo.push_back(app.g);
  if (app.undo.size() > 50) app.undo.erase(app.undo.begin());
  app.redo.clear();
}

static void markDirty() {
  app.dirty = true;
  updateTitle();
}

static void editNodeNumber(int id) {
  Node* n = findNode(app.g, id);
  if (!n) return;
  std::string value = std::to_string(n->number);
  TextDialog dlg("Номер узла", value);
  if (!dlg.run(value)) return;

  const char* p = value.c_str();
  char* end = nullptr;
  long v = std::strtol(p, &end, 10);
  while (end && (*end == ' ' || *end == '\t')) end++;
  if (end == p || (end && *end) || v <= 0 || v > 99999) {
    fl_alert("Введите целое число от 1 до 99999");
    return;
  }
  if (numberUsed(app.g, (int)v, id)) {
    fl_alert("Номер %ld уже занят", v);
    return;
  }
  if ((int)v == n->number) return;

  pushUndo();
  n = findNode(app.g, id);
  if (!n) return;
  n->number = (int)v;
  markDirty();
  if (canvas) canvas->redraw();
}

static void editEdgeLabel(int id) {
  Edge* e = nullptr;
  for (Edge& x : app.g.edges)
    if (x.id == id) { e = &x; break; }
  if (!e) return;
  std::string value = e->label;
  TextDialog dlg("Подпись связи", value);
  if (!dlg.run(value) || value == e->label) return;
  pushUndo();
  for (Edge& x : app.g.edges)
    if (x.id == id) { x.label = value; break; }
  markDirty();
  if (canvas) canvas->redraw();
}

// Первый свободный участок листа — для кнопки «+ Узел».
static void addNodeAuto() {
  const double d = app.g.style.nodeD;
  for (double y = d / 2 + 5; y + d / 2 <= PAGE_H_MM - 5; y += 5) {
    for (double x = d / 2 + 5; x + d / 2 <= PAGE_W_MM - 5; x += 5) {
      bool free = true;
      for (const Node& n : app.g.nodes) {
        double dx = x - n.cx, dy = y - n.cy;
        if (std::sqrt(dx * dx + dy * dy) < (d + n.d) / 2 + 3) { free = false; break; }
      }
      if (free) { createNodeAt(x, y); return; }
    }
  }
  createNodeAt(PAGE_W_MM / 2, PAGE_H_MM / 2);
}

static bool createEdge(int from, int to) {
  if (from == to || from <= 0 || to <= 0) return false;
  if (!findNode(app.g, from) || !findNode(app.g, to)) return false;
  if (edgeExists(app.g, from, to)) return false;
  pushUndo();
  Edge e;
  e.id = app.g.nextId++;
  e.from = from;
  e.to = to;
  app.g.edges.push_back(e);
  app.selKind = 2;
  app.selId = e.id;
  markDirty();
  return true;
}

static void createNodeAt(double mmx, double mmy) {
  pushUndo();
  Node n;
  n.id = app.g.nextId++;
  n.d = app.g.style.nodeD;
  n.number = nextNodeNumber(app.g);
  double r = n.d / 2;
  n.cx = (float)std::max(r, std::min(PAGE_W_MM - r, snapMm(mmx, app.g.style)));
  n.cy = (float)std::max(r, std::min(PAGE_H_MM - r, snapMm(mmy, app.g.style)));
  app.g.nodes.push_back(n);
  app.selKind = 1;
  app.selId = n.id;
  markDirty();
  if (canvas) canvas->redraw();
}

static void deleteSelected() {
  if (!app.selKind) return;
  if (app.selKind == 1 && !findNode(app.g, app.selId)) return;
  if (app.selKind == 2) {
    bool found = false;
    for (const Edge& e : app.g.edges)
      if (e.id == app.selId) { found = true; break; }
    if (!found) return;
  }

  pushUndo();
  if (app.selKind == 1) {
    int id = app.selId;
    app.g.nodes.erase(std::remove_if(app.g.nodes.begin(), app.g.nodes.end(),
                                     [id](const Node& n) { return n.id == id; }),
                      app.g.nodes.end());
    app.g.edges.erase(std::remove_if(app.g.edges.begin(), app.g.edges.end(),
                                     [id](const Edge& e) { return e.from == id || e.to == id; }),
                      app.g.edges.end());
  } else {
    int id = app.selId;
    app.g.edges.erase(std::remove_if(app.g.edges.begin(), app.g.edges.end(),
                                     [id](const Edge& e) { return e.id == id; }),
                      app.g.edges.end());
  }
  app.selKind = app.selId = 0;
  markDirty();
  if (canvas) canvas->redraw();
}

static void doUndo() {
  if (app.undo.empty()) return;
  app.redo.push_back(app.g);
  app.g = app.undo.back();
  app.undo.pop_back();
  app.selKind = app.selId = 0;
  app.dirty = true;
  updateTitle();
  if (canvas) {
    canvas->redraw();
    Canvas::updateStatus();
  }
}

static void doRedo() {
  if (app.redo.empty()) return;
  app.undo.push_back(app.g);
  app.g = app.redo.back();
  app.redo.pop_back();
  app.selKind = app.selId = 0;
  app.dirty = true;
  updateTitle();
  if (canvas) {
    canvas->redraw();
    Canvas::updateStatus();
  }
}

// ---------------------------------------------------------------- настройки

static const char* FONT_DEFAULT_LABEL = "Системный";

enum StyleField {
  SF_COL_TEXT, SF_COL_FILL, SF_COL_BORDER, SF_COL_EDGE, SF_COL_PAGE
};

class SettingsDlg;

static SettingsDlg* settingsDlg = nullptr;

class SettingsDlg {
 public:
  Fl_Window win;
  Fl_Choice* fontChoice = nullptr;
  Fl_Value_Input* fontPt = nullptr;
  Fl_Value_Input* edgePt = nullptr;
  Fl_Value_Input* nodeD = nullptr;
  Fl_Value_Input* lineW = nullptr;
  Fl_Value_Input* gridMm = nullptr;
  Fl_Check_Button* cbGrid = nullptr;
  Fl_Check_Button* cbSnap = nullptr;
  Fl_Check_Button* cbArrow = nullptr;
  Fl_Button* colorBtn[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
  std::vector<std::string> fonts;

  SettingsDlg() : win(500, 400, "Настройки") {
    win.set_modal();
    win.begin();
    fonts.reserve(8192);
    fonts.emplace_back(FONT_DEFAULT_LABEL);
    int count = Fl::set_fonts(nullptr);
    for (int i = 0; i < count; i++) {
      const char* name = Fl::get_font_name((Fl_Font)i, nullptr);
      if (!name || !*name) continue;
      bool seen = false;
      for (const std::string& s : fonts)
        if (s == name) { seen = true; break; }
      if (!seen) fonts.emplace_back(name);
    }

    int y = 12;
    new Fl_Box(10, y, 150, 26, "Шрифт:");
    fontChoice = new Fl_Choice(165, y, 320, 26);
    for (const std::string& s : fonts) fontChoice->add(s.c_str());
    fontChoice->callback(cbFont, this);

    const struct { const char* label; Fl_Value_Input** field; double step; } nums[] = {
      {"Размер номера, pt:", &fontPt, 1},
      {"Размер подписей связей, pt:", &edgePt, 1},
      {"Диаметр узла, мм:", &nodeD, 1},
      {"Толщина линий, мм:", &lineW, 0.1},
      {"Шаг сетки, мм:", &gridMm, 1},
    };
    y += 36;
    for (const auto& f : nums) {
      new Fl_Box(10, y, 150, 26, f.label);
      Fl_Value_Input* v = new Fl_Value_Input(165, y, 100, 26);
      v->step(f.step);
      v->callback(cbNum, this);
      v->when(FL_WHEN_RELEASE_ALWAYS);
      *f.field = v;
      y += 32;
    }

    cbArrow = new Fl_Check_Button(165, y, 200, 24, "Стрелки на связях");
    cbArrow->callback(cbToggle, this);
    cbArrow->when(FL_WHEN_CHANGED);
    y += 30;
    cbGrid = new Fl_Check_Button(165, y, 120, 24, "Сетка");
    cbGrid->callback(cbToggle, this);
    cbGrid->when(FL_WHEN_CHANGED);
    cbSnap = new Fl_Check_Button(285, y, 200, 24, "Привязка к сетке");
    cbSnap->callback(cbToggle, this);
    cbSnap->when(FL_WHEN_CHANGED);
    y += 38;

    new Fl_Box(10, y, 150, 24, "Цвета:");
    const char* names[5] = {"Текст", "Заливка", "Рамка", "Связи", "Лист"};
    for (int i = 0; i < 5; i++) {
      colorBtn[i] = new Fl_Button(10 + i * 96, y, 90, 30, names[i]);
      colorBtn[i]->box(FL_DOWN_BOX);
      colorBtn[i]->callback(cbColor, (void*)(intptr_t)(SF_COL_TEXT + i));
    }
    y += 48;

    Fl_Button* apply = new Fl_Button(10, y, 240, 30, "Применить размер ко всем");
    apply->callback(cbApplyAll, this);
    Fl_Button* close = new Fl_Button(365, y, 120, 30, "Закрыть");
    close->callback(cbClose, this);
    win.callback(cbClose, this);
    win.end();
    centerOnMain(win);
  }

  void syncFromStyle() {
    const Style& st = app.g.style;
    fontChoice->value(0);
    bool found = st.fontFamily.empty();
    for (size_t i = 1; i < fonts.size() && !found; i++)
      if (fonts[i] == st.fontFamily) { fontChoice->value((int)i); found = true; }
    if (!found) {
      // Шрифт из файла может отсутствовать в системе — сохраняем его в списке,
      // чтобы настройки не меняли стиль молча.
      fonts.push_back(st.fontFamily);
      fontChoice->add(fonts.back().c_str());
      fontChoice->value((int)fonts.size() - 1);
    }
    fontPt->value(st.fontPt);
    edgePt->value(st.edgeFontPt);
    nodeD->value(st.nodeD);
    lineW->value(st.lineWidth);
    gridMm->value(st.gridMm);
    cbArrow->value(st.arrow ? 1 : 0);
    cbGrid->value(st.grid ? 1 : 0);
    cbSnap->value(st.snap ? 1 : 0);
    for (int i = 0; i < 5; i++) colorBtn[i]->color(styleColor(i));
    win.redraw();
  }

  Fl_Color styleColor(int i) const {
    const Style& st = app.g.style;
    switch (i) {
      case 0: return st.colText;
      case 1: return st.colFill;
      case 2: return st.colBorder;
      case 3: return st.colEdge;
      default: return st.colPage;
    }
  }

  void setStyleColor(int i, Fl_Color c) {
    Style& st = app.g.style;
    switch (i) {
      case 0: st.colText = c; break;
      case 1: st.colFill = c; break;
      case 2: st.colBorder = c; break;
      case 3: st.colEdge = c; break;
      default: st.colPage = c; break;
    }
  }

  // Читает все поля и переносит их в стиль.
  void applyAll() {
    Style before = app.g.style;
    Style& st = app.g.style;
    int fi = fontChoice->value();
    st.fontFamily = fi > 0 ? fonts[(size_t)fi] : std::string();
    st.fontPt = (float)std::max(4.0, std::min(96.0, fontPt->value()));
    st.edgeFontPt = (float)std::max(4.0, std::min(96.0, edgePt->value()));
    st.nodeD = (float)std::max(5.0, std::min(80.0, nodeD->value()));
    st.lineWidth = (float)std::max(0.1, std::min(3.0, lineW->value()));
    st.gridMm = (float)std::max(1.0, std::min(50.0, gridMm->value()));
    st.arrow = cbArrow->value() != 0;
    st.grid = cbGrid->value() != 0;
    st.snap = cbSnap->value() != 0;
    syncFromStyle();
    if (!sameStyle(before, st)) {
      markDirty();
      if (canvas) canvas->redraw();
    }
  }

  static void cbFont(Fl_Widget*, void* v) { ((SettingsDlg*)v)->applyAll(); }
  static void cbNum(Fl_Widget*, void* v) { ((SettingsDlg*)v)->applyAll(); }
  static void cbToggle(Fl_Widget*, void* v) { ((SettingsDlg*)v)->applyAll(); }
  static void cbClose(Fl_Widget*, void* v) {
    SettingsDlg* d = (SettingsDlg*)v;
    d->applyAll();
    d->win.hide();
  }

  static void cbColor(Fl_Widget* w, void* v) {
    int idx = (int)(intptr_t)v - SF_COL_TEXT;
    SettingsDlg* d = settingsDlg;
    Fl_Color c = d->styleColor(idx);
    uchar r = 0, g = 0, b = 0;
    Fl::get_color(c, r, g, b);
    if (fl_color_chooser("Выбор цвета", r, g, b)) {
      c = fl_rgb_color(r, g, b);
      d->setStyleColor(idx, c);
      d->colorBtn[idx]->color(c);
      d->colorBtn[idx]->redraw();
      markDirty();
      if (canvas) canvas->redraw();
    }
    (void)w;
  }

  static void cbApplyAll(Fl_Widget*, void* v) {
    SettingsDlg* d = (SettingsDlg*)v;
    d->applyAll();
    pushUndo();
    for (Node& n : app.g.nodes) n.d = app.g.style.nodeD;
    markDirty();
    if (canvas) canvas->redraw();
  }
};

static void openSettings() {
  if (!settingsDlg) settingsDlg = new SettingsDlg();
  settingsDlg->syncFromStyle();
  settingsDlg->win.show();
}

// ---------------------------------------------------------------- файлы

static std::string colorToHex(Fl_Color c) {
  uchar r = 0, g = 0, b = 0;
  Fl::get_color(c, r, g, b);
  char buf[10];
  std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", r, g, b);
  return buf;
}

static Fl_Color hexToColor(const char* s) {
  unsigned v = 0;
  if (std::sscanf(s, "#%x", &v) != 1) return FL_BLACK;
  return fl_rgb_color((v >> 16) & 255, (v >> 8) & 255, v & 255);
}

// Последний использованный стиль — для новых документов.
static void loadPrefs(Style& st) {
  Fl_Preferences p(Fl_Preferences::USER, "graph-editor", "settings");
  char fam[256] = "";
  p.get("font", fam, "", sizeof(fam));
  st.fontFamily = fam;
  p.get("font_pt", st.fontPt, st.fontPt);
  p.get("edge_pt", st.edgeFontPt, st.edgeFontPt);
  p.get("node_d", st.nodeD, st.nodeD);
  p.get("line", st.lineWidth, st.lineWidth);
  p.get("grid_mm", st.gridMm, st.gridMm);
  int tmp = 0;
  p.get("arrow", tmp, st.arrow ? 1 : 0); st.arrow = tmp != 0;
  p.get("grid", tmp, st.grid ? 1 : 0); st.grid = tmp != 0;
  p.get("snap", tmp, st.snap ? 1 : 0); st.snap = tmp != 0;
  char c[16];
  p.get("col_text", c, colorToHex(st.colText).c_str(), sizeof(c)); st.colText = hexToColor(c);
  p.get("col_fill", c, colorToHex(st.colFill).c_str(), sizeof(c)); st.colFill = hexToColor(c);
  p.get("col_border", c, colorToHex(st.colBorder).c_str(), sizeof(c)); st.colBorder = hexToColor(c);
  p.get("col_edge", c, colorToHex(st.colEdge).c_str(), sizeof(c)); st.colEdge = hexToColor(c);
  p.get("col_page", c, colorToHex(st.colPage).c_str(), sizeof(c)); st.colPage = hexToColor(c);
}

static void savePrefs(const Style& st) {
  Fl_Preferences p(Fl_Preferences::USER, "graph-editor", "settings");
  p.set("font", st.fontFamily.c_str());
  p.set("font_pt", st.fontPt);
  p.set("edge_pt", st.edgeFontPt);
  p.set("node_d", st.nodeD);
  p.set("line", st.lineWidth);
  p.set("grid_mm", st.gridMm);
  p.set("arrow", st.arrow ? 1 : 0);
  p.set("grid", st.grid ? 1 : 0);
  p.set("snap", st.snap ? 1 : 0);
  p.set("col_text", colorToHex(st.colText).c_str());
  p.set("col_fill", colorToHex(st.colFill).c_str());
  p.set("col_border", colorToHex(st.colBorder).c_str());
  p.set("col_edge", colorToHex(st.colEdge).c_str());
  p.set("col_page", colorToHex(st.colPage).c_str());
  p.flush();
}

static void writeQuoted(FILE* f, const std::string& s) {
  std::fputc('"', f);
  for (char c : s) {
    if (c == '\\' || c == '"') {
      std::fputc('\\', f);
      std::fputc(c, f);
    } else if (c == '\n') {
      std::fputs("\\n", f);
    } else {
      std::fputc(c, f);
    }
  }
  std::fputc('"', f);
}

static bool readQuoted(const char*& p, std::string& out) {
  if (*p != '"') return false;
  p++;
  out.clear();
  while (*p && *p != '"') {
    if (*p == '\\' && p[1]) {
      p++;
      char c = *p++;
      if (c == 'n') out.push_back('\n');
      else out.push_back(c);
    } else {
      out.push_back(*p++);
    }
  }
  if (*p != '"') return false;
  p++;
  return true;
}

static bool saveGraph(const Graph& g, const std::string& path, std::string& err) {
  FILE* f = fl_fopen(path.c_str(), "wb");
  if (!f) {
    err = "Не удалось открыть файл для записи: " + path;
    return false;
  }
  const Style& st = g.style;
  std::fputs("graph 2\n", f);
  std::fputs("style font=", f);
  writeQuoted(f, st.fontFamily);
  std::fprintf(f, " font_pt=%g edge_pt=%g node_d=%g line=%g"
                  " arrow=%d grid=%d grid_mm=%g snap=%d\n",
               st.fontPt, st.edgeFontPt, st.nodeD, st.lineWidth,
               st.arrow ? 1 : 0, st.grid ? 1 : 0, st.gridMm, st.snap ? 1 : 0);
  std::fprintf(f, "color text=%s fill=%s border=%s edge=%s page=%s\n",
               colorToHex(st.colText).c_str(), colorToHex(st.colFill).c_str(),
               colorToHex(st.colBorder).c_str(), colorToHex(st.colEdge).c_str(),
               colorToHex(st.colPage).c_str());
  for (const Node& n : g.nodes) {
    std::fprintf(f, "node %d %.2f %.2f %.2f %d\n",
                 n.id, n.cx, n.cy, n.d, n.number);
  }
  for (const Edge& e : g.edges) {
    std::fprintf(f, "edge %d %d %d ", e.id, e.from, e.to);
    writeQuoted(f, e.label);
    std::fputc('\n', f);
  }
  bool ok = !std::ferror(f);
  std::fclose(f);
  if (!ok) err = "Ошибка записи файла: " + path;
  return ok;
}

static bool readStyleLine(const char* p, Style& st) {
  while (*p) {
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) break;
    const char* k = p;
    while (*p && *p != '=' && *p != ' ' && *p != '\t') p++;
    std::string key(k, p - k);
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '=') return false;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (key == "font") {
      std::string s;
      if (!readQuoted(p, s)) return false;
      st.fontFamily = s;
      continue;
    }
    char* end = nullptr;
    double v = std::strtod(p, &end);
    if (end == p) return false;
    p = end;
    if (key == "font_pt") st.fontPt = (float)v;
    else if (key == "edge_pt") st.edgeFontPt = (float)v;
    else if (key == "node_d") st.nodeD = (float)v;
    else if (key == "node_w") st.nodeD = (float)v;
    else if (key == "node_h") st.nodeD = std::min(st.nodeD, (float)v);
    else if (key == "line") st.lineWidth = (float)v;
    else if (key == "grid_mm") st.gridMm = (float)v;
    else if (key == "arrow") st.arrow = v != 0;
    else if (key == "grid") st.grid = v != 0;
    else if (key == "snap") st.snap = v != 0;
  }
  return true;
}

static bool readColorLine(const char* p, Style& st) {
  while (*p) {
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) break;
    const char* k = p;
    while (*p && *p != '=' && *p != ' ' && *p != '\t') p++;
    std::string key(k, p - k);
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '=') return false;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    const char* v = p;
    while (*p && *p != ' ' && *p != '\t') p++;
    std::string val(v, p - v);
    Fl_Color c = hexToColor(val.c_str());
    if (key == "text") st.colText = c;
    else if (key == "fill") st.colFill = c;
    else if (key == "border") st.colBorder = c;
    else if (key == "edge") st.colEdge = c;
    else if (key == "page") st.colPage = c;
  }
  return true;
}

static bool loadGraph(Graph& out, const std::string& path, std::string& err) {
  FILE* f = fl_fopen(path.c_str(), "rb");
  if (!f) {
    err = "Не удалось открыть файл: " + path;
    return false;
  }
  Graph g;
  char buf[8192];
  int lineNo = 0;
  int version = 2;
  bool ok = true;
  while (fgets(buf, sizeof(buf), f)) {
    lineNo++;
    size_t len = std::strlen(buf);
    while (len && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) buf[--len] = 0;
    if (!len || buf[0] == '#') continue;

    if (!std::strncmp(buf, "graph ", 6)) {
      int ver = std::atoi(buf + 6);
      if (ver > 2) {
        err = "Файл создан более новой версией программы";
        ok = false;
        break;
      }
      if (ver >= 1) version = ver;
    } else if (!std::strncmp(buf, "style ", 6)) {
      ok = readStyleLine(buf + 6, g.style);
    } else if (!std::strncmp(buf, "color ", 6)) {
      ok = readColorLine(buf + 6, g.style);
    } else if (!std::strncmp(buf, "node ", 5) || !std::strncmp(buf, "edge ", 5)) {
      bool isNode = buf[0] == 'n';
      const char* p = buf + 5;
      char* end = nullptr;
      long id = std::strtol(p, &end, 10);
      if (end == p) {
        ok = false;
      } else if (isNode) {
        p = end;
        if (version <= 1) {
          // Старый формат: node id x y w h "текст" — превращаем в круг.
          double v[4];
          for (int i = 0; i < 4 && ok; i++) {
            v[i] = std::strtod(p, &end);
            if (end == p) ok = false;
            else p = end;
          }
          std::string text;
          if (ok) {
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '"' && !readQuoted(p, text)) ok = false;
          }
          if (ok) {
            Node n;
            n.id = (int)id;
            n.cx = (float)(v[0] + v[2] / 2);
            n.cy = (float)(v[1] + v[3] / 2);
            n.d = (float)std::min(v[2], v[3]);
            n.number = 0;
            char* te = nullptr;
            long num = std::strtol(text.c_str(), &te, 10);
            while (te && (*te == ' ' || *te == '\t')) te++;
            if (te != text.c_str() && te && !*te && num > 0 && num <= 99999)
              n.number = (int)num;
            g.nodes.push_back(n);
          }
        } else {
          // Новый формат: node id cx cy d number
          double cx, cy, d;
          cx = std::strtod(p, &end); if (end == p) ok = false; else p = end;
          if (ok) { cy = std::strtod(p, &end); if (end == p) ok = false; else p = end; }
          if (ok) { d = std::strtod(p, &end); if (end == p) ok = false; else p = end; }
          long num = 0;
          if (ok) {
            num = std::strtol(p, &end, 10);
            if (end == p) ok = false; else p = end;
          }
          if (ok) {
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '"') { std::string ignored; if (!readQuoted(p, ignored)) ok = false; }
          }
          if (ok) {
            Node n;
            n.id = (int)id;
            n.cx = (float)cx;
            n.cy = (float)cy;
            n.d = (float)d;
            n.number = (int)num;
            g.nodes.push_back(n);
          }
        }
      } else {
        p = end;
        long from = std::strtol(p, &end, 10);
        if (end == p) ok = false;
        else {
          p = end;
          long to = std::strtol(p, &end, 10);
          if (end == p) ok = false;
          else {
            p = end;
            while (*p == ' ' || *p == '\t') p++;
            std::string label;
            if (*p == '"' && !readQuoted(p, label)) ok = false;
            if (ok) {
              Edge e;
              e.id = (int)id;
              e.from = (int)from;
              e.to = (int)to;
              e.label = label;
              g.edges.push_back(e);
            }
          }
        }
      }
    }
    if (!ok) {
      err = "Ошибка в строке " + std::to_string(lineNo);
      break;
    }
  }
  std::fclose(f);
  if (!ok) return false;

  // Проверка целостности, номеров и вычисление следующего id.
  int maxId = 0;
  std::vector<int> ids;
  std::vector<int> usedNumbers;
  for (Node& n : g.nodes) {
    if (n.d <= 0) {
      err = "Некорректный диаметр узла " + std::to_string(n.id);
      return false;
    }
    for (int seen : ids)
      if (seen == n.id) { err = "Повторяющийся id " + std::to_string(n.id); return false; }
    ids.push_back(n.id);
    maxId = std::max(maxId, n.id);
    bool dup = false;
    for (int u : usedNumbers) if (u == n.number) dup = true;
    if (n.number <= 0 || n.number > 99999 || dup) n.number = 0;
    else usedNumbers.push_back(n.number);
  }
  for (Node& n : g.nodes) {
    if (n.number) continue;
    for (int v = 1;; ++v) {
      bool used = false;
      for (int u : usedNumbers) if (u == v) used = true;
      if (!used) { n.number = v; usedNumbers.push_back(v); break; }
    }
  }
  for (const Edge& e : g.edges) {
    for (int seen : ids)
      if (seen == e.id) { err = "Повторяющийся id " + std::to_string(e.id); return false; }
    ids.push_back(e.id);
    maxId = std::max(maxId, e.id);
    if (!findNode(g, e.from) || !findNode(g, e.to)) {
      err = "Связь " + std::to_string(e.id) + " ссылается на несуществующий узел";
      return false;
    }
  }
  g.nextId = maxId + 1;
  out = g;
  return true;
}

// ---------------------------------------------------------------- экспорт

static Fl_RGB_Image* renderPage(const Graph& g, int W, int H) {
  Fl_Image_Surface surf(W, H);
  Fl_Surface_Device::push_current(&surf);
  fl_color(g.style.colPage);
  fl_rectf(0, 0, W, H);
  drawScene(g, (double)W / PAGE_W_MM, 0, 0, true, 0, 0);
  Fl_RGB_Image* img = surf.image();
  Fl_Surface_Device::pop_current();
  return img;
}

static bool exportPng(const Graph& g, const std::string& path, std::string& err) {
  const int W = (int)std::lround(PAGE_W_MM * 300.0 / MM_PER_IN);
  const int H = (int)std::lround(PAGE_H_MM * 300.0 / MM_PER_IN);
  Fl_RGB_Image* img = renderPage(g, W, H);
  int ret = img ? fl_write_png(path.c_str(), img) : -1;
  delete img;
  if (ret != 0) {
    err = "Не удалось записать PNG: " + path;
    return false;
  }
  return true;
}

static bool exportSvg(const Graph& g, const std::string& path, std::string& err) {
  // 96 DPI: 1122 x 794 px — это ровно A4 при печати из браузера/редактора.
  const int W = (int)std::lround(PAGE_W_MM * 96.0 / MM_PER_IN);
  const int H = (int)std::lround(PAGE_H_MM * 96.0 / MM_PER_IN);
  FILE* f = fl_fopen(path.c_str(), "wb");
  if (!f) {
    err = "Не удалось открыть файл для записи: " + path;
    return false;
  }
  {
    Fl_SVG_File_Surface surf(W, H, f);
    Fl_Surface_Device::push_current(&surf);
    fl_color(g.style.colPage);
    fl_rectf(0, 0, W, H);
    drawScene(g, (double)W / PAGE_W_MM, 0, 0, true, 0, 0);
    Fl_Surface_Device::pop_current();
  }   // деструктор дописывает SVG и закрывает файл
  return true;
}

// ---------------------------------------------------------------- печать

#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#endif

static bool printGraph(const Graph& g, std::string& err) {
#ifdef _WIN32
  PRINTDLG pd;
  ZeroMemory(&pd, sizeof(pd));
  pd.lStructSize = sizeof(pd);
  if (win) pd.hwndOwner = (HWND)fl_xid(win);
  pd.Flags = PD_RETURNDC | PD_NOSELECTION | PD_NOPAGENUMS | PD_USEDEVMODECOPIESANDCOLLATE;

  HGLOBAL hDevMode = GlobalAlloc(GHND, sizeof(DEVMODE));
  if (hDevMode) {
    DEVMODE* dm = (DEVMODE*)GlobalLock(hDevMode);
    ZeroMemory(dm, sizeof(DEVMODE));
    dm->dmSize = sizeof(DEVMODE);
    dm->dmFields = DM_ORIENTATION | DM_PAPERSIZE;
    dm->dmOrientation = DMORIENT_LANDSCAPE;
    dm->dmPaperSize = DMPAPER_A4;
    GlobalUnlock(hDevMode);
    pd.hDevMode = hDevMode;
  }

  if (!PrintDlg(&pd)) {
    if (pd.hDevMode) GlobalFree(pd.hDevMode);
    return true;   // отмена — не ошибка
  }
  if (!pd.hDC) {
    if (pd.hDevMode) GlobalFree(pd.hDevMode);
    err = "Не удалось создать контекст принтера";
    return false;
  }

  const int W = (int)std::lround(PAGE_W_MM * 300.0 / MM_PER_IN);
  const int H = (int)std::lround(PAGE_H_MM * 300.0 / MM_PER_IN);
  Fl_RGB_Image* img = renderPage(g, W, H);
  bool ok = true;
  if (!img || img->d() != 3) {
    err = "Не удалось подготовить изображение для печати";
    ok = false;
  } else {
    DOCINFOA di;
    ZeroMemory(&di, sizeof(di));
    di.cbSize = sizeof(di);
    di.lpszDocName = "Graph";
    if (StartDocA(pd.hDC, &di) <= 0) {
      err = "Принтер недоступен";
      ok = false;
    } else {
      StartPage(pd.hDC);
      int pw = GetDeviceCaps(pd.hDC, HORZRES);
      int ph = GetDeviceCaps(pd.hDC, VERTRES);
      double scale = std::min((double)pw / W, (double)ph / H);
      int dw = (int)std::lround(W * scale);
      int dh = (int)std::lround(H * scale);
      int dx = (pw - dw) / 2;
      int dy = (ph - dh) / 2;

      // FLTK даёт RGB, а StretchDIBits с BI_RGB ждёт BGR — переводим в 32-бит BGRA.
      const uchar* src = (const uchar*)img->data()[0];
      int ld = img->ld();
      std::vector<uchar> dib((size_t)W * H * 4);
      for (int y = 0; y < H; y++) {
        const uchar* row = src + (size_t)y * ld;
        uchar* dst = &dib[(size_t)y * W * 4];
        for (int x = 0; x < W; x++) {
          dst[0] = row[2];
          dst[1] = row[1];
          dst[2] = row[0];
          dst[3] = 255;
          row += 3;
          dst += 4;
        }
      }

      BITMAPINFO bi;
      ZeroMemory(&bi, sizeof(bi));
      bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
      bi.bmiHeader.biWidth = W;
      bi.bmiHeader.biHeight = -H;   // сверху вниз
      bi.bmiHeader.biPlanes = 1;
      bi.bmiHeader.biBitCount = 32;
      bi.bmiHeader.biCompression = BI_RGB;

      SetStretchBltMode(pd.hDC, HALFTONE);
      SetBrushOrgEx(pd.hDC, 0, 0, nullptr);
      StretchDIBits(pd.hDC, dx, dy, dw, dh, 0, 0, W, H,
                    dib.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
      EndPage(pd.hDC);
      EndDoc(pd.hDC);
    }
  }
  delete img;
  DeleteDC(pd.hDC);
  if (pd.hDevMode) GlobalFree(pd.hDevMode);
  if (pd.hDevNames) GlobalFree(pd.hDevNames);
  return ok;
#else
  Fl_Printer printer;
  if (printer.begin_job(1) != 0) return true;   // отмена
  bool ok = printer.begin_page() == 0;
  if (ok) {
    int pw = 0, ph = 0;
    printer.printable_rect(&pw, &ph);
    double upm = 96.0 / MM_PER_IN;
    double scale = std::min(pw / (PAGE_W_MM * upm), ph / (PAGE_H_MM * upm));
    double ox = (pw - PAGE_W_MM * upm * scale) / 2;
    double oy = (ph - PAGE_H_MM * upm * scale) / 2;
    drawScene(g, upm * scale, ox, oy, true, 0, 0);
    printer.end_page();
  }
  printer.end_job();
  (void)g;
  (void)err;
  return ok;
#endif
}

// ---------------------------------------------------------------- тестовый граф

static void makeTestGraph() {
  Graph& g = app.g;
  g.nodes.clear();
  g.edges.clear();
  g.nextId = 1;

  auto addNode = [&](float cx, float cy) {
    Node n;
    n.id = g.nextId++;
    n.cx = cx; n.cy = cy; n.d = g.style.nodeD;
    n.number = (int)g.nodes.size() + 1;
    g.nodes.push_back(n);
    return n.id;
  };

  int a = addNode(60, 105);
  int b = addNode(150, 70);
  int c = addNode(240, 105);

  Edge e1; e1.id = g.nextId++; e1.from = a; e1.to = b; e1.label = "да";
  Edge e2; e2.id = g.nextId++; e2.from = a; e2.to = c; e2.label = "нет";
  Edge e3; e3.id = g.nextId++; e3.from = b; e3.to = c; e3.label = "";
  g.edges.push_back(e1);
  g.edges.push_back(e2);
  g.edges.push_back(e3);
}

// ---------------------------------------------------------------- глобальные виджеты

void Canvas::updateStatus() {
  if (!status || !canvas) return;
  char buf[320];
  if (canvas->linkMode) {
    std::snprintf(buf, sizeof(buf),
                  canvas->linkFrom
                      ? "  Режим связи: выберите второй узел   ·   Esc — выйти"
                      : "  Режим связи: выберите первый узел   ·   Esc — выйти");
  } else {
    std::snprintf(buf, sizeof(buf),
                  "  Масштаб %d%%   ·   двойной клик — узел   ·   L — режим связи"
                  "   ·   колесо — зум   ·   пустое место — панорама",
                  (int)std::lround(canvas->view.zoom * 100));
  }
  status->copy_label(buf);
}

static void updateTitle() {
  if (!win) return;
  size_t slash = app.path.find_last_of("/\\");
  std::string name = app.path.empty() ? "Без имени"
                    : app.path.substr(slash == std::string::npos ? 0 : slash + 1);
  std::string t = name + (app.dirty ? " *" : "") + " — Редактор графов";
  win->copy_label(t.c_str());
}

// ---------------------------------------------------------------- меню

static std::string ensureExtension(std::string path, const char* ext) {
  size_t n = std::strlen(ext);
  if (path.size() < n || path.compare(path.size() - n, n, ext) != 0) path += ext;
  return path;
}

static bool saveTo(const std::string& path) {
  std::string err;
  if (!saveGraph(app.g, path, err)) {
    fl_alert("%s", err.c_str());
    return false;
  }
  app.path = path;
  app.dirty = false;
  updateTitle();
  return true;
}

// Системный диалог на Windows; встроенный FLTK на Linux (без GTK/portal).
static bool chooseFile(const char* title, const char* pattern,
                       const char* preset, bool save, std::string& out) {
#ifdef _WIN32
  Fl_Native_File_Chooser fc(save ? Fl_Native_File_Chooser::BROWSE_SAVE_FILE
                                 : Fl_Native_File_Chooser::BROWSE_FILE);
  fc.title(title);
  std::string filter = std::string(title) + "\t" + pattern;
  fc.filter(filter.c_str());
  fc.preset_file(preset);
  if (fc.show() != 0 || !fc.filename()) return false;
  out = fc.filename();
  return true;
#else
  Fl_File_Chooser fc(preset, pattern,
                     save ? Fl_File_Chooser::CREATE : Fl_File_Chooser::SINGLE,
                     title);
  fc.show();
  while (fc.shown()) Fl::wait();
  if (fc.count() == 0) return false;
  out = fc.value(1);
  return true;
#endif
}

static bool saveAsDialog() {
  std::string def = app.path.empty() ? "graph.graph" : app.path;
  std::string path;
  if (!chooseFile("Сохранить граф", "*.graph", def.c_str(), true, path)) return false;
  return saveTo(ensureExtension(path, ".graph"));
}

static bool saveCurrent() {
  if (app.path.empty()) return saveAsDialog();
  return saveTo(app.path);
}

// true — можно продолжать (сохранили или отказались от изменений).
static bool confirmDiscard() {
  if (!app.dirty) return true;
  int c = fl_choice("Есть несохранённые изменения. Сохранить?",
                    "Отмена", "Не сохранять", "Сохранить");
  if (c == 0) return false;
  if (c == 2) return saveCurrent();
  return true;
}

static void cbNew(Fl_Widget*, void*) {
  if (!confirmDiscard()) return;
  app.g = Graph();
  loadPrefs(app.g.style);
  app.path.clear();
  app.dirty = false;
  app.selKind = app.selId = 0;
  app.undo.clear();
  app.redo.clear();
  canvas->fit();
  updateTitle();
  Canvas::updateStatus();
}

static void cbOpen(Fl_Widget*, void*) {
  if (!confirmDiscard()) return;
  std::string path;
  if (!chooseFile("Открыть граф", "*.graph", "", false, path)) return;

  Graph g;
  std::string err;
  if (!loadGraph(g, path, err)) {
    fl_alert("%s", err.c_str());
    return;
  }
  app.g = g;
  app.path = path;
  app.dirty = false;
  app.selKind = app.selId = 0;
  app.undo.clear();
  app.redo.clear();
  canvas->fit();
  updateTitle();
  Canvas::updateStatus();
}

static void cbSave(Fl_Widget*, void*) { saveCurrent(); }
static void cbSaveAs(Fl_Widget*, void*) { saveAsDialog(); }

static void cbUndo(Fl_Widget*, void*) { doUndo(); }
static void cbRedo(Fl_Widget*, void*) { doRedo(); }
static void cbDelete(Fl_Widget*, void*) { deleteSelected(); }
static void cbSettings(Fl_Widget*, void*) { openSettings(); }

static void cbLinkToggle(Fl_Widget*, void*) {
  if (!canvas) return;
  canvas->linkMode = !canvas->linkMode;
  canvas->linkFrom = 0;
  canvas->drag = Canvas::DRAG_NONE;
  if (linkBtn) { linkBtn->value(canvas->linkMode ? 1 : 0); linkBtn->redraw(); }
  Canvas::updateStatus();
  canvas->redraw();
  canvas->take_focus();
}

static void cbLink(Fl_Widget* w, void*) {
  if (!canvas) return;
  canvas->linkMode = ((Fl_Light_Button*)w)->value() != 0;
  canvas->linkFrom = 0;
  canvas->drag = Canvas::DRAG_NONE;
  canvas->hoverNode = 0;
  Canvas::updateStatus();
  canvas->redraw();
  canvas->take_focus();
}

static void cbExportPng(Fl_Widget*, void*) {
  std::string path;
  if (!chooseFile("Экспорт в PNG", "*.png", "graph.png", true, path)) return;
  path = ensureExtension(path, ".png");
  std::string err;
  if (!exportPng(app.g, path, err))
    fl_alert("%s", err.c_str());
  else
    fl_message("Сохранено: %s\n3508 × 2480 px, 300 DPI, A4 landscape", path.c_str());
}

static void cbExportSvg(Fl_Widget*, void*) {
  std::string path;
  if (!chooseFile("Экспорт в SVG", "*.svg", "graph.svg", true, path)) return;
  path = ensureExtension(path, ".svg");
  std::string err;
  if (!exportSvg(app.g, path, err))
    fl_alert("%s", err.c_str());
  else
    fl_message("Сохранено: %s\nВекторный A4 landscape", path.c_str());
}

static void cbPrint(Fl_Widget*, void*) {
  std::string err;
  if (!printGraph(app.g, err))
    fl_alert("%s", err.c_str());
}

static void cbExit(Fl_Widget*, void*) {
  if (confirmDiscard()) win->hide();
}

static void cbWinClose(Fl_Widget*, void*) {
  if (confirmDiscard()) win->hide();
}

static void cbAbout(Fl_Widget*, void*) {
  fl_message("Редактор графов 1.1\n\nFLTK %d.%d.%d\nA4 %s, 297 × 210 мм",
             FL_MAJOR_VERSION, FL_MINOR_VERSION, FL_PATCH_VERSION,
             "landscape");
}

static void cbHelp(Fl_Widget*, void*) {
  fl_message("Управление:\n\n"
             "двойной клик по пустому месту — новый узел\n"
             "двойной клик по узлу — изменить номер\n"
             "кнопка «Связь» (L): кликнуть два узла или протянуть между ними\n"
             "тянуть узел — переместить, за край круга — быстрая связь\n"
             "двойной клик по связи — подпись\n"
             "Delete — удалить, Ctrl+Z / Ctrl+Y — отмена / повтор\n"
             "колесо — зум, пустое место — панорама\n"
             "Ctrl+0 — вписать лист, Ctrl+E — экспорт PNG");
}

static void cbZoomActual(Fl_Widget*, void*) { canvas->actualSize(); Canvas::updateStatus(); }
static void cbFit(Fl_Widget*, void*) { canvas->fit(); Canvas::updateStatus(); }

static void cbToggleGrid(Fl_Widget* w, void*) {
  app.g.style.grid = ((Fl_Menu_Item*)w)->value() != 0;
  markDirty();
  canvas->redraw();
}

static void cbToggleSnap(Fl_Widget* w, void*) {
  app.g.style.snap = ((Fl_Menu_Item*)w)->value() != 0;
  markDirty();
}

static Fl_Menu_Item menuitems[] = {
  {"&Файл", 0, nullptr, nullptr, FL_SUBMENU},
    {"&Новый", FL_CTRL + 'n', cbNew},
    {"&Открыть…", FL_CTRL + 'o', cbOpen},
    {"&Сохранить", FL_CTRL + 's', cbSave},
    {"Сохранить &как…", FL_CTRL + FL_SHIFT + 's', cbSaveAs},
    {"", 0, nullptr, nullptr, FL_MENU_DIVIDER},
    {"Экспорт &PNG…", FL_CTRL + 'e', cbExportPng},
    {"Экспорт &SVG…", 0, cbExportSvg},
    {"&Печать…", FL_CTRL + 'p', cbPrint},
    {"", 0, nullptr, nullptr, FL_MENU_DIVIDER},
    {"В&ыход", FL_CTRL + 'q', cbExit},
    {nullptr},
  {"&Правка", 0, nullptr, nullptr, FL_SUBMENU},
    {"&Отменить", FL_CTRL + 'z', cbUndo},
    {"&Повторить", FL_CTRL + 'y', cbRedo},
    {"", 0, nullptr, nullptr, FL_MENU_DIVIDER},
    {"&Удалить", FL_Delete, cbDelete},
    {"Режим &связи", 'l', cbLinkToggle},
    {"&Настройки…", 0, cbSettings},
    {nullptr},
  {"&Вид", 0, nullptr, nullptr, FL_SUBMENU},
    {"&Вписать лист", FL_CTRL + '0', cbFit},
    {"Масштаб &100%", 0, cbZoomActual},
    {"", 0, nullptr, nullptr, FL_MENU_DIVIDER},
    {"&Сетка", 0, cbToggleGrid, nullptr, FL_MENU_TOGGLE | FL_MENU_VALUE},
    {"&Привязка к сетке", 0, cbToggleSnap, nullptr, FL_MENU_TOGGLE | FL_MENU_VALUE},
    {nullptr},
  {"&Справка", 0, nullptr, nullptr, FL_SUBMENU},
    {"&Управление", 0, cbHelp},
    {"&О программе", 0, cbAbout},
    {nullptr},
  {nullptr}
};

// ---------------------------------------------------------------- main

int main(int argc, char** argv) {
  // Режимы: [файл.graph], --open file.graph, --render out.png, --demo
  std::string renderPath, openPath, startupError;
  bool demo = false;
  for (int i = 1; i < argc; i++) {
    if (!std::strcmp(argv[i], "--render") && i + 1 < argc) renderPath = argv[++i];
    else if (!std::strcmp(argv[i], "--open") && i + 1 < argc) openPath = argv[++i];
    else if (!std::strcmp(argv[i], "--demo")) demo = true;
    else if (argv[i][0] != '-') openPath = argv[i];
  }

  Fl::set_fonts(nullptr);
  Fl::scheme("gtk+");
  loadPrefs(app.g.style);

  if (!openPath.empty()) {
    Graph g;
    if (loadGraph(g, openPath, startupError)) {
      app.g = g;
      app.path = openPath;
    }
  } else if (demo) {
    makeTestGraph();
  }

  if (!renderPath.empty()) {
    std::string err;
    if (!startupError.empty()) {
      std::fprintf(stderr, "%s\n", startupError.c_str());
      return 1;
    }
    if (!exportPng(app.g, renderPath, err)) {
      std::fprintf(stderr, "%s\n", err.c_str());
      return 1;
    }
    return 0;
  }

  win = new MainWindow(1220, 860, "Редактор графов");
  win->begin();

  menuBar = new Fl_Menu_Bar(0, 0, 1220, MENU_H);
  menuBar->copy(menuitems);

  const int toolbarY = MENU_H;
  Fl_Button* bAdd = new Fl_Button(6, toolbarY + 3, 90, TOOLBAR_H - 6, "+ Узел");
  bAdd->callback([](Fl_Widget*, void*) { addNodeAuto(); });
  Fl_Button* bSet = new Fl_Button(102, toolbarY + 3, 110, TOOLBAR_H - 6, "Настройки");
  bSet->callback(cbSettings);
  Fl_Button* bPng = new Fl_Button(218, toolbarY + 3, 90, TOOLBAR_H - 6, "PNG");
  bPng->callback(cbExportPng);
  Fl_Button* bSvg = new Fl_Button(314, toolbarY + 3, 90, TOOLBAR_H - 6, "SVG");
  bSvg->callback(cbExportSvg);
  Fl_Button* bPrint = new Fl_Button(410, toolbarY + 3, 90, TOOLBAR_H - 6, "Печать");
  bPrint->callback(cbPrint);
  linkBtn = new Fl_Light_Button(506, toolbarY + 3, 90, TOOLBAR_H - 6, "Связь");
  linkBtn->callback(cbLink);

  const int canvasY = MENU_H + TOOLBAR_H;
  canvas = new Canvas(0, canvasY, 1220, 860 - canvasY - STATUS_H);

  status = new Fl_Box(0, 860 - STATUS_H, 1220, STATUS_H);
  status->box(FL_FLAT_BOX);
  status->color(fl_rgb_color(240, 240, 240));
  status->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  status->labelsize(12);
  win->end();

  // Раскладку делает MainWindow::resize; resizable(canvas) растягивал бы
  // вместе с канвасом и кнопки панели.
  win->resizable(nullptr);
  win->size_range(700, 500);
  win->callback(cbWinClose);
  win->show();
  canvas->fit();
  canvas->take_focus();
  Canvas::updateStatus();
  updateTitle();
  if (!startupError.empty())
    fl_alert("Не удалось открыть файл:\n%s", startupError.c_str());

  int ret = Fl::run();
  savePrefs(app.g.style);
  return ret;
}
