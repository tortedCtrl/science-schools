// src/utils/colors.ts

export const BASE_COLORS = [
  '#eb2f96', '#1890ff', '#52c41a', '#faad14',
  '#722ed1', '#13c2c2', '#fa541c', '#2f54eb',
];

/**
 * Генерация цвета по индексу без жёсткого лимита:
 *  - первые 8 — базовые цвета;
 *  - дальше — те же 8 с вариацией светлоты/насыщенности (циклами).
 */
export function colorForIndex(index: number): string {
  const n = BASE_COLORS.length;
  const base = BASE_COLORS[index % n];
  const cycle = Math.floor(index / n);
  if (cycle === 0) return base;

  const variant = cycle % 4;
  const r = parseInt(base.slice(1, 3), 16);
  const g = parseInt(base.slice(3, 5), 16);
  const b = parseInt(base.slice(5, 7), 16);
  const mix = (c: number, target: number, t: number) =>
    Math.round(c + (target - c) * t);
  const toHex = (c: number) => c.toString(16).padStart(2, '0');

  let rr = r;
  let gg = g;
  let bb = b;
  if (variant === 1) {
    rr = mix(r, 255, 0.35); gg = mix(g, 255, 0.35); bb = mix(b, 255, 0.35);
  } else if (variant === 2) {
    rr = mix(r, 0, 0.35); gg = mix(g, 0, 0.35); bb = mix(b, 0, 0.35);
  } else if (variant === 3) {
    rr = mix(r, 255, 0.15); gg = mix(g, 0, 0.15); bb = mix(b, 0, 0.15);
  }
  return `#${toHex(rr)}${toHex(gg)}${toHex(bb)}`;
}