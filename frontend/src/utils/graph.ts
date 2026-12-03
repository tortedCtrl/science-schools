// src/utils/graph.ts
import { MAX_DISPLAYED_NODES } from '../constants';
import type { AlgorithmMode, GraphData, GraphLink, GraphNode } from '../types';

export type SerializableGraph = {
  algorithm: AlgorithmMode;
  nodes: {
    id: string;
    name: string | null;
    community_id: number | null;
    communities: { community_id: number }[];
    institution_name: string | null;
    weighted_degree: number | null;
  }[];
  links: {
    source: string;
    target: string;
    weight?: number;
  }[];
};

export function serializeGraphData(
  data: GraphData,
  algorithm: AlgorithmMode,
  memberships: ReadonlyMap<string, number[]> = new Map()
): SerializableGraph {
  const nodeIds = new Set(data.nodes.map((node) => String(node.id)));
  const nodes = data.nodes.map((node) => {
    const communityIds = [
      ...new Set(
        memberships.get(String(node.id)) ??
          (node.community_id == null ? [] : [node.community_id])
      ),
    ];
    return {
      id: String(node.id),
      name: node.name ?? null,
      community_id: node.community_id ?? communityIds[0] ?? null,
      communities: communityIds.map((community_id) => ({ community_id })),
      institution_name: node.info ?? null,
      weighted_degree: node.weighted_degree ?? null,
    };
  });
  const links = data.links.flatMap((link) => {
    const source = getLinkId(link.source);
    const target = getLinkId(link.target);
    if (!nodeIds.has(source) || !nodeIds.has(target)) return [];
    return [{ source, target, weight: link.weight }];
  });
  return { algorithm, nodes, links };
}

/**
 * Безопасное чтение ID связи (для обхода d3-объектов,
 * которыми d3-force заменяет source/target после первого рендера).
 */
export const getLinkId = (linkProp: unknown): string => {
  if (typeof linkProp === 'string') return linkProp;
  if (typeof linkProp === 'number') return String(linkProp);
  if (typeof linkProp === 'object' && linkProp !== null && 'id' in linkProp) {
    const id = linkProp.id;
    if (typeof id === 'string' || typeof id === 'number') return String(id);
  }
  return '';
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
 * Скачивание blob. Пытается открыть системный диалог сохранения
 * (File System Access API), иначе — обычная ссылка <a download>.
 */
export async function saveBlobFile(
  blob: Blob,
  suggestedName: string
): Promise<void> {
  const saveWindow = window as Window & {
    showSaveFilePicker?: (options: {
      suggestedName: string;
      types: { description: string; accept: Record<string, string[]> }[];
    }) => Promise<{
      createWritable: () => Promise<{
        write: (data: Blob) => Promise<void>;
        close: () => Promise<void>;
      }>;
    }>;
  };
  if (typeof saveWindow.showSaveFilePicker === 'function') {
    try {
      const handle = await saveWindow.showSaveFilePicker({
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
    } catch (err: unknown) {
      // Пользователь отменил — тихо выходим.
      if (
        typeof err === 'object' &&
        err !== null &&
        'name' in err &&
        err.name === 'AbortError'
      ) {
        return;
      }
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
