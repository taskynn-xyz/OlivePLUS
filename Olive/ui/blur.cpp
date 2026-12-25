#include "blur.h"

#include <QSysInfo>
#include <QtGlobal>

#include "global/parallel.h"

void olive::ui::blur(QImage& result, const QRect& rect, int radius, bool alphaOnly) {
  int tab[] = { 14, 10, 8, 6, 5, 5, 4, 3, 3, 3, 3, 2, 2, 2, 2, 2, 2 };
  int alpha = (radius < 1)  ? 16 : (radius > 17) ? 1 : tab[radius-1];

  int r1 = rect.top();
  int r2 = rect.bottom();
  int c1 = rect.left();
  int c2 = rect.right();

  int bpl = result.bytesPerLine();
  unsigned char* bits = result.bits();

  int i1 = 0;
  int i2 = 3;

  if (alphaOnly)
    i1 = i2 = (QSysInfo::ByteOrder == QSysInfo::BigEndian ? 0 : 3);

  const int cols = c2 - c1 + 1;
  const int rows = r2 - r1 + 1;
  if (cols <= 0 || rows <= 0) return;

  // Each pass works on independent columns or rows, so it can run over several CPU threads.
  olive::parallel_for(cols, [&](int begin, int end) {
    for (int ci=begin;ci<end;ci++) {
      const int col = c1 + ci;
      int rgba[4] = { 0, 0, 0, 0 };
      unsigned char* p = bits + (r1 * bpl) + (col * 4);
      for (int i = i1; i <= i2; i++)
        rgba[i] = p[i] << 4;

      p += bpl;
      for (int j = r1; j < r2; j++, p += bpl)
        for (int i = i1; i <= i2; i++)
          p[i] = (rgba[i] += ((p[i] << 4) - rgba[i]) * alpha / 16) >> 4;
    }
  });

  olive::parallel_for(rows, [&](int begin, int end) {
    for (int ri=begin;ri<end;ri++) {
      const int row = r1 + ri;
      int rgba[4] = { 0, 0, 0, 0 };
      unsigned char* p = bits + (row * bpl) + (c1 * 4);
      for (int i = i1; i <= i2; i++)
        rgba[i] = p[i] << 4;

      p += 4;
      for (int j = c1; j < c2; j++, p += 4)
        for (int i = i1; i <= i2; i++)
          p[i] = (rgba[i] += ((p[i] << 4) - rgba[i]) * alpha / 16) >> 4;
    }
  });

  olive::parallel_for(cols, [&](int begin, int end) {
    for (int ci=begin;ci<end;ci++) {
      const int col = c1 + ci;
      int rgba[4] = { 0, 0, 0, 0 };
      unsigned char* p = bits + (r2 * bpl) + (col * 4);
      for (int i = i1; i <= i2; i++)
        rgba[i] = p[i] << 4;

      p -= bpl;
      for (int j = r1; j < r2; j++, p -= bpl)
        for (int i = i1; i <= i2; i++)
          p[i] = (rgba[i] += ((p[i] << 4) - rgba[i]) * alpha / 16) >> 4;
    }
  });

  olive::parallel_for(rows, [&](int begin, int end) {
    for (int ri=begin;ri<end;ri++) {
      const int row = r1 + ri;
      int rgba[4] = { 0, 0, 0, 0 };
      unsigned char* p = bits + (row * bpl) + (c2 * 4);
      for (int i = i1; i <= i2; i++)
        rgba[i] = p[i] << 4;

      p -= 4;
      for (int j = c1; j < c2; j++, p -= 4)
        for (int i = i1; i <= i2; i++)
          p[i] = (rgba[i] += ((p[i] << 4) - rgba[i]) * alpha / 16) >> 4;
    }
  });
}
