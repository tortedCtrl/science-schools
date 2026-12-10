// src/hooks/useDrilldownColors.ts
import { useMemo } from 'react';
import { colorForIndex } from '../utils/colors';

/**
 * Цвета выделенных сообществ.
 *  - highlightedCommunityColors: по порядку highlightedNodeIds (до дриллдауна).
 *  - drilldownColors: по порядку drilldownCommunityIds (после дриллдауна).
 *  - communityColorMap: активная карта (drilldown, если активен, иначе highlighted).
 */
export function useDrilldownColors(
  highlightedNodeIds: ReadonlySet<string>,
  drilldownCommunityIds: number[] | null,
  drilldownActive: boolean
) {
  const highlightedCommunityColors = useMemo(() => {
    const map = new Map<number, string>();
    let index = 0;
    for (const id of highlightedNodeIds) {
      if (!String(id).startsWith('community-')) continue;
      const cid = Number(String(id).replace('community-', ''));
      if (!Number.isFinite(cid)) continue;
      map.set(cid, colorForIndex(index));
      index += 1;
    }
    return map;
  }, [highlightedNodeIds]);

  const drilldownColors = useMemo(() => {
    const map = new Map<number, string>();
    if (!drilldownCommunityIds) return map;
    drilldownCommunityIds.forEach((cid, index) => {
      map.set(cid, colorForIndex(index));
    });
    return map;
  }, [drilldownCommunityIds]);

  const communityColorMap = drilldownActive
    ? drilldownColors
    : highlightedCommunityColors;

  return { highlightedCommunityColors, drilldownColors, communityColorMap };
}