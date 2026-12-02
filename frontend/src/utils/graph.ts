// src/utils/graph.ts
import { MAX_DISPLAYED_NODES } from '../constants';
import type { GraphData, GraphLink, GraphNode } from '../types';

/**
 * Безопасное чтение ID связи (для обхода d3-объектов,
 * которыми d3-force заменяет source/target после первого рендера).
 */
export const getLinkId = (linkProp: any): string => {
  if (!linkProp) return '';
  if (typeof linkProp === 'object') return linkProp.id || '';
  return String(linkProp);
};

/**
 * Обрезает граф до maxNodes вершин и фильтрует связи по оставшимся id.
 * Возвращает также флаг, было ли обрезание.
 */
export function limitGraph(
  data: GraphData,
  maxNodes: number = MAX_DISPLAYED_NODES
): { data: GraphData; truncated: boolean; total: number } {
  const total = data.nodes.length;
  if (total <= maxNodes) {
    return { data, truncated: false, total };
  }
  const nodes = data.nodes.slice(0, maxNodes);
  const ids = new Set(nodes.map((n) => String(n.id)));
  const links = data.links.filter(
    (l) => ids.has(getLinkId(l.source)) && ids.has(getLinkId(l.target))
  );
  return { data: { nodes, links }, truncated: true, total };
}

/**
 * Скачивание JSON. Пытается открыть системный диалог сохранения
 * (File System Access API), иначе — обычная ссылка <a download>.
 */
export async function saveJsonFile(
  data: unknown,
  suggestedName: string
): Promise<void> {
  const json = JSON.stringify(data, null, 2);
  const blob = new Blob([json], { type: 'application/json' });

  const anyWindow = window as any;
  if (typeof anyWindow.showSaveFilePicker === 'function') {
    try {
      const handle = await anyWindow.showSaveFilePicker({
        suggestedName,
        types: [
          {
            description: 'JSON',
            accept: { 'application/json': ['.json'] },
          },
        ],
      });
      const writable = await handle.createWritable();
      await writable.write(blob);
      await writable.close();
      return;
    } catch (err: any) {
      // Пользователь отменил — тихо выходим.
      if (err?.name === 'AbortError') return;
      // Иначе падаем в фолбэк.
    }
  }

  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = suggestedName;
  document.body.appendChild(a);
  a.click();
  document.body.removeChild(a);
  URL.revokeObjectURL(url);
}

/** Уникальный id для сообщений чата. */
export function uid(): string {
  return Math.random().toString(36).slice(2) + Date.now().toString(36);
}

export function isHiddenLink(link: GraphLink): boolean {
  return Boolean(link?.isHidden);
}

export function nodeId(node: GraphNode | string): string {
  return typeof node === 'string' ? node : String(node.id);
}
