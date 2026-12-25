// src/App.tsx
import {
  useCallback,
  useEffect,
  useLayoutEffect,
  useMemo,
  useRef,
  useState,
} from 'react';
import * as d3 from 'd3-force';
import {
  fetchClusterNeighborhood,
  fetchNeighborhood,
  useCommunityTopics,
  useGraph,
  type CommunityTopic,
} from './hooks/backend';
import { useBigClamCommunities } from './hooks/useBigClamCommunities';
import { useDrilldownColors } from './hooks/useDrilldownColors';
import { useHotkeys } from './hooks/useHotkeys';
import { useSemanticSearch } from './hooks/useSemanticSearch';
import { useNodeCanvasObject } from './hooks/useNodeCanvasObject';
import { SummaryPanel } from './components/SummaryPanel/SummaryPanel';
import type { LeftTab } from './components/SummaryPanel/SummaryPanel.types';
import { SemanticSearch } from './components/SemanticSearch';
import { InfoPanel } from './components/InfoPanel/InfoPanel';
import { GraphView } from './components/GraphView/GraphView';
import type { ForceGraphHandle } from './components/GraphView/GraphView.types';
import {
  DOUBLE_CLICK_MS,
  MAX_DISPLAYED_NODES,
  TOAST_DURATION_MS,
} from './constants';
import {
  getLinkId,
  limitGraph,
  saveBlobFile,
  serializeGraphData,
} from './utils/graph';
import type { AlgorithmMode, GraphData, GraphNode } from './types';
import './App.css';

const MIN_ZOOM_SCALE = 0.35;
const MAX_ZOOM_SCALE = 4;
const INITIAL_ZOOM_SCALE = 1.2;
const AUTHOR_RADIUS = 6;
const COMMUNITY_RADIUS = AUTHOR_RADIUS * 1.5; // 9
const EMPTY_MEMBERSHIPS: ReadonlyMap<string, number[]> = new Map();

type Toast = { id: string; text: string } | null;

const isCommunityNode = (n: GraphNode): boolean =>
  String(n?.id ?? '').startsWith('community-');

export default function App() {
  const fetchLeidenData = useGraph('leiden');
  const fetchBigClamData = useGraph('bigclam');
  const fetchGraphChiData = useGraph('graphchi');

  const [algorithmMode, setAlgorithmMode] = useState<AlgorithmMode>('bigclam');

  const semanticSearch = useSemanticSearch(algorithmMode);
  const clearSemanticSearch = semanticSearch.clear;
  const semanticResult = semanticSearch.state.status === 'ready'
    ? semanticSearch.state.result
    : null;
  const semanticAuthorIds = useMemo(() => new Set(
    semanticResult?.articles.flatMap((article) =>
      article.authors?.map((author) => String(author.id)) ?? []
    )
  ), [semanticResult]);

  const [searchName, setSearchName] = useState('');
  const [searchDepth, setSearchDepth] = useState(1);
  const [vCap, setVCap] = useState<number>(MAX_DISPLAYED_NODES);
  const [loading, setLoading] = useState(false);
  const [graphStatus, setGraphStatus] = useState<
    'loading' | 'ready' | 'empty' | 'error'
  >('loading');

  const [fullGraphData, setFullGraphData] = useState<GraphData>({
    nodes: [],
    links: [],
  });
  const [topicNeighborhood, setTopicNeighborhood] = useState<GraphData | null>(
    null
  );
  const [topicNeighborhoodMemberships, setTopicNeighborhoodMemberships] =
    useState<Map<string, number[]> | null>(null);
  const [graphData, setGraphData] = useState<GraphData>({
    nodes: [],
    links: [],
  });
  const [rawGraph, setRawGraph] = useState<GraphData>({
    nodes: [],
    links: [],
  });

  const [bigClamMemberships, setBigClamMemberships] = useState<
    Map<string, number[]>
  >(new Map());
  const [graphChiMemberships, setGraphChiMemberships] = useState<
    Map<string, number[]>
  >(new Map());

  const lastFullJsonRef = useRef<GraphData | null>(null);

  const [highlightedNodeIds, setHighlightedNodeIds] = useState<Set<string>>(
    new Set()
  );
  // FIX: пунктирная обводка (авторы выбранного кластера в Leiden).
  const [dashedNodeIds, setDashedNodeIds] = useState<Set<string>>(new Set());
  const [mainSearchNodeId, setMainSearchNodeId] = useState<string | null>(null);

  const [drilldownCommunityIds, setDrilldownCommunityIds] = useState<
    number[] | null
  >(null);
  const [drilldownActive, setDrilldownActive] = useState(false);

  const [selectedNode, setSelectedNode] = useState<GraphNode | null>(null);
  const [leftOpen, setLeftOpen] = useState(true);
  const [rightOpen, setRightOpen] = useState(true);
  const [leftTab, setLeftTab] = useState<LeftTab>('filters');
  const [toast, setToast] = useState<Toast>(null);
  const toastTimerRef = useRef<number | null>(null);
  const pendingSearchRef = useRef(false);

  const selectedCommunityId =
    typeof selectedNode?.community_id === 'number'
      ? selectedNode.community_id
      : null;

  const fetchCommunityTopics = useCommunityTopics(
    algorithmMode,
    selectedCommunityId
  );

  const activeMemberships =
    algorithmMode === 'bigclam' ? bigClamMemberships : graphChiMemberships;

  const displayedMemberships =
    topicNeighborhoodMemberships ??
    (algorithmMode === 'leiden' ? EMPTY_MEMBERSHIPS : activeMemberships);

  const bigClamCommunities = useBigClamCommunities(
    rawGraph,
    bigClamMemberships
  );

  const { drilldownColors, communityColorMap } = useDrilldownColors(
    highlightedNodeIds,
    drilldownCommunityIds,
    drilldownActive
  );

  const viewportRef = useRef<HTMLDivElement>(null!);
  const graphRef = useRef<ForceGraphHandle | undefined>(undefined);
  const [viewportSize, setViewportSize] = useState({ w: 0, h: 0 });

  const clickTimerRef = useRef<number | null>(null);
  const pendingClickNodeRef = useRef<GraphNode | null>(null);

  const showToast = useCallback((text: string) => {
    if (toastTimerRef.current != null) {
      window.clearTimeout(toastTimerRef.current);
    }
    setToast({ id: String(Date.now()), text });
    toastTimerRef.current = window.setTimeout(() => {
      setToast(null);
      toastTimerRef.current = null;
    }, TOAST_DURATION_MS);
  }, []);

  useLayoutEffect(() => {
    const el = viewportRef.current;
    if (!el) return;
    const update = () => {
      const r = el.getBoundingClientRect();
      if (r.width <= 1 || r.height <= 1) return;
      setViewportSize({
        w: Math.max(1, Math.floor(r.width)),
        h: Math.max(1, Math.floor(r.height)),
      });
    };
    const ro = new ResizeObserver(update);
    ro.observe(el);
    update();
    window.addEventListener('resize', update);
    return () => {
      ro.disconnect();
      window.removeEventListener('resize', update);
    };
  }, [algorithmMode]);

  const reloadLeidenGraph = useCallback(async (): Promise<GraphData> => {
    setLoading(true);
    setGraphStatus('loading');
    try {
      const data = await fetchLeidenData();
      const nodes = Array.isArray(data?.nodes) ? data.nodes : [];
      const links = Array.isArray(data?.links) ? data.links : [];
      const full = { nodes, links };
      lastFullJsonRef.current = full;
      setFullGraphData(full);
      setGraphData(full);
      setSelectedNode(null);
      setGraphStatus(full.nodes.length === 0 ? 'empty' : 'ready');
      return full;
    } catch (error) {
      console.error('Leiden graph API error:', error);
      const empty = { nodes: [], links: [] };
      lastFullJsonRef.current = empty;
      setFullGraphData(empty);
      setGraphData(empty);
      setGraphStatus('error');
      return empty;
    } finally {
      setLoading(false);
    }
  }, [fetchLeidenData]);

  const neighborhoodRequest = useRef(0);
  const resetNeighborhood = useCallback(() => {
    neighborhoodRequest.current++;
    setTopicNeighborhood(null);
    setTopicNeighborhoodMemberships(null);
    setSelectedNode(null);
    setMainSearchNodeId(null);
    setHighlightedNodeIds(new Set());
  }, []);

  const switchAlgorithmMode = useCallback((mode: AlgorithmMode) => {
    if (mode === algorithmMode) return;
    neighborhoodRequest.current++;
    clearSemanticSearch();
    setAlgorithmMode((prev) => {
      if (prev === mode) return prev;
      setTopicNeighborhood(null);
      setTopicNeighborhoodMemberships(null);
      setSelectedNode(null);
      setHighlightedNodeIds(new Set());
      setDashedNodeIds(new Set());
      setMainSearchNodeId(null);
      return mode;
    });
  }, [algorithmMode, clearSemanticSearch]);

  useEffect(() => {
    let isMounted = true;
    async function loadMode() {
      if (algorithmMode === 'leiden' && pendingSearchRef.current) {
        return;
      }

      setLoading(true);
      setGraphStatus('loading');
      setTopicNeighborhood(null);
      setTopicNeighborhoodMemberships(null);
      setSelectedNode(null);
      setMainSearchNodeId(null);
      setHighlightedNodeIds(new Set());
      setDashedNodeIds(new Set());

      try {
        if (algorithmMode === 'leiden') {
          await reloadLeidenGraph();
          return;
        }
        if (algorithmMode === 'bigclam') {
          const { memberships: membershipMap, nodes, links } =
            await fetchBigClamData();
          if (!isMounted) return;
          setBigClamMemberships(membershipMap);
          const full = { nodes, links };
          lastFullJsonRef.current = full;
          setRawGraph(full);
          setGraphStatus(
            nodes.length === 0 || membershipMap.size === 0 ? 'empty' : 'ready'
          );
          if (drilldownActive && fullGraphData.nodes.length === 0) {
            void reloadLeidenGraph();
          }
          return;
        }

        const { memberships: membershipMap, nodes, links } =
          await fetchGraphChiData();
        if (!isMounted) return;
        setGraphChiMemberships(membershipMap);
        const full = { nodes, links };
        lastFullJsonRef.current = full;
        setGraphData(full);
        setGraphStatus(nodes.length === 0 ? 'empty' : 'ready');
      } catch (error) {
        console.error(`${algorithmMode} graph error:`, error);
        if (algorithmMode === 'bigclam') {
          setBigClamMemberships(new Map());
          setRawGraph({ nodes: [], links: [] });
        } else if (algorithmMode === 'graphchi') {
          setGraphChiMemberships(new Map());
          setGraphData({ nodes: [], links: [] });
        }
        setGraphStatus('error');
      } finally {
        if (isMounted) setLoading(false);
      }
    }
    loadMode();
    return () => {
      isMounted = false;
    };
  }, [
    algorithmMode,
    fetchBigClamData,
    fetchGraphChiData,
    reloadLeidenGraph,
    drilldownActive,
    fullGraphData.nodes.length,
  ]);

  const drilldownGraph = useMemo(() => {
    if (!drilldownCommunityIds || drilldownCommunityIds.length === 0) {
      return null;
    }
    const wanted = new Set<string>();
    for (const [id, comms] of bigClamMemberships) {
      if (drilldownCommunityIds.some((c) => comms.includes(c))) {
        wanted.add(id);
      }
    }
    const base =
      algorithmMode === 'bigclam' && rawGraph.nodes.length > 0
        ? rawGraph
        : fullGraphData;
    const nodes = base.nodes.filter((n) => wanted.has(String(n.id)));
    const ids = new Set(nodes.map((n) => String(n.id)));
    const links = base.links.filter(
      (l) => ids.has(getLinkId(l.source)) && ids.has(getLinkId(l.target))
    );
    return { nodes, links } as GraphData;
  }, [
    drilldownCommunityIds,
    bigClamMemberships,
    rawGraph,
    fullGraphData,
    algorithmMode,
  ]);

  const limited = useMemo(() => {
    let source: GraphData;
    if (topicNeighborhood !== null) {
      source = topicNeighborhood;
    } else if (semanticAuthorIds.size > 0) {
      source = algorithmMode === 'bigclam' ? rawGraph
        : algorithmMode === 'leiden' ? fullGraphData
          : graphData;
    } else if (algorithmMode !== 'graphchi' && drilldownGraph !== null) {
      source = drilldownGraph;
    } else if (algorithmMode === 'bigclam') {
      source = bigClamCommunities;
    } else {
      source = graphData;
    }
    if (!topicNeighborhood && semanticAuthorIds.size > 0) {
      const matched = source.nodes.filter((node) => semanticAuthorIds.has(String(node.id)));
      const others = source.nodes.filter((node) => !semanticAuthorIds.has(String(node.id)));
      source = { nodes: [...matched, ...others], links: source.links };
    }
    const cap = vCap === 0 ? MAX_DISPLAYED_NODES : vCap;
    return limitGraph(source, Math.min(cap, MAX_DISPLAYED_NODES));
  }, [
    algorithmMode,
    topicNeighborhood,
    drilldownGraph,
    bigClamCommunities,
    rawGraph,
    fullGraphData,
    semanticAuthorIds,
    graphData,
    vCap,
  ]);

  const displayLimited = limited;
  const visibleSemanticAuthorCount = useMemo(
    () => limited.data.nodes.filter((node) => semanticAuthorIds.has(String(node.id))).length,
    [limited, semanticAuthorIds]
  );

  const visibleCommunityIds = useMemo(() => {
    const ids: string[] = [];
    for (const n of displayLimited.data.nodes) {
      if (String(n.id).startsWith('community-')) ids.push(String(n.id));
    }
    return ids;
  }, [displayLimited.data.nodes]);

  useEffect(() => {
    if (!displayLimited.truncated) return;
    const timer = window.setTimeout(() => {
      showToast(
        `Граф слишком большой: показано ${displayLimited.data.nodes.length} из ${displayLimited.total} вершин.`
      );
    }, 0);
    return () => window.clearTimeout(timer);
  }, [
    displayLimited.data.nodes.length,
    displayLimited.total,
    displayLimited.truncated,
    showToast,
  ]);

  useEffect(() => {
    const graph = graphRef.current;
    if (!graph) return;
    if (displayLimited.data.nodes.length === 0) return;

    const isBigclam = algorithmMode === 'bigclam';
    const nodeCount = displayLimited.data.nodes.length;

    const chargeStrength = isBigclam
      ? -Math.max(250, Math.min(900, nodeCount * 60))
      : -Math.max(80, Math.min(300, nodeCount * 3));

    const linkDistance = isBigclam
      ? Math.max(80, Math.min(160, Math.sqrt(nodeCount) * 40))
      : Math.max(40, Math.min(90, Math.sqrt(nodeCount) * 9));

    const linkStrength = isBigclam ? 0.4 : 0.2;

    graph.d3Force('charge')?.strength(chargeStrength);
    graph.d3Force('link')?.distance(linkDistance).strength(linkStrength);

    if (isBigclam) {
      graph.d3Force(
        'collide',
        d3
          .forceCollide((node: GraphNode) => {
            if (isCommunityNode(node)) return COMMUNITY_RADIUS + 6;
            return AUTHOR_RADIUS + 4;
          })
          .strength(0.7)
          .iterations(1)
      );
    } else {
      graph.d3Force('collide', null);
    }

    graph.d3Force('center')?.strength(isBigclam ? 0.06 : 0.03);

    graph.d3ReheatSimulation?.();
  }, [
    algorithmMode,
    displayLimited.data.nodes.length,
    displayLimited.data.links.length,
  ]);

  const [communityTopicsResult, setCommunityTopicsResult] = useState<{
    requestKey: string;
    topics: CommunityTopic[];
    error: string | null;
  } | null>(null);
  const communityTopicsRequestKey = `${algorithmMode}:${selectedCommunityId ?? ''}`;
  const currentCommunityTopics =
    communityTopicsResult?.requestKey === communityTopicsRequestKey
      ? communityTopicsResult
      : null;
  const communityTopics = currentCommunityTopics?.topics ?? [];
  const communityTopicsError = currentCommunityTopics?.error ?? null;
  const communityTopicsLoading =
    selectedCommunityId !== null && currentCommunityTopics === null;

  useEffect(() => {
    if (selectedCommunityId == null) return;
    let active = true;
    fetchCommunityTopics()
      .then((topics) => {
        if (active) {
          setCommunityTopicsResult({
            requestKey: communityTopicsRequestKey,
            topics,
            error: null,
          });
        }
      })
      .catch((error: unknown) => {
        console.error('Community topics API error:', error);
        if (active) {
          setCommunityTopicsResult({
            requestKey: communityTopicsRequestKey,
            topics: [],
            error: 'Не удалось загрузить темы научных школ.',
          });
        }
      });
    return () => {
      active = false;
    };
  }, [fetchCommunityTopics, communityTopicsRequestKey, selectedCommunityId]);

  const runSearch = useCallback(
    (full: GraphData, query: string, depth: number) => {
      const baseLinks = full.links.filter((link) => !link.isHidden);

      if (!query.trim()) {
        setGraphData({ nodes: full.nodes, links: baseLinks });
        setMainSearchNodeId(null);
        setHighlightedNodeIds(new Set());
        setDashedNodeIds(new Set());
        return;
      }

      const targetNode = full.nodes.find(
        (n) =>
          String(n.name).toLowerCase().includes(query.toLowerCase()) ||
          String(n.id) === query
      );
      if (!targetNode) {
        setGraphData({ nodes: [], links: [] });
        setSelectedNode(null);
        setMainSearchNodeId(null);
        setHighlightedNodeIds(new Set());
        setDashedNodeIds(new Set());
        return;
      }

      setSelectedNode(targetNode);
      setMainSearchNodeId(String(targetNode.id));
      const visited = new Set<string>([String(targetNode.id)]);
      let current = new Set<string>([String(targetNode.id)]);
      for (let d = 0; d < depth; d++) {
        const next = new Set<string>();
        baseLinks.forEach((link) => {
          const s = getLinkId(link.source);
          const t = getLinkId(link.target);
          if (current.has(s) && !visited.has(t)) {
            visited.add(t);
            next.add(t);
          }
          if (current.has(t) && !visited.has(s)) {
            visited.add(s);
            next.add(s);
          }
        });
        if (!next.size) break;
        current = next;
      }
      const filteredLinks = baseLinks.filter((link) => {
        const s = getLinkId(link.source);
        const t = getLinkId(link.target);
        return visited.has(s) && visited.has(t);
      });
      const filteredNodes = full.nodes.filter((n) => visited.has(String(n.id)));
      setGraphData({ nodes: filteredNodes, links: filteredLinks });
      setHighlightedNodeIds(new Set([String(targetNode.id)]));
    },
    []
  );

  const applyFiltersAndSearch = useCallback(async () => {
    setTopicNeighborhood(null);
    setTopicNeighborhoodMemberships(null);

    if (algorithmMode !== 'leiden') {
      if (!searchName.trim()) return;

      pendingSearchRef.current = true;
      switchAlgorithmMode('leiden');
      try {
        const full = await reloadLeidenGraph();
        runSearch(full, searchName, searchDepth);
      } finally {
        pendingSearchRef.current = false;
      }
      return;
    }

    const full = await reloadLeidenGraph();
    runSearch(full, searchName, searchDepth);
  }, [
    algorithmMode,
    searchName,
    searchDepth,
    reloadLeidenGraph,
    runSearch,
    switchAlgorithmMode,
  ]);

  const handleAuthorChoose = async (authorId: number, focus = false) => {
    const cap = vCap === 0 ? MAX_DISPLAYED_NODES : vCap;
    if (!Number.isInteger(cap) || cap < 1 || cap > MAX_DISPLAYED_NODES) {
      showToast(`Лимит вершин должен быть от 1 до ${MAX_DISPLAYED_NODES}.`);
      return;
    }

    setLoading(true);
    setGraphStatus('loading');
    resetNeighborhood();
    setDashedNodeIds(new Set());
    const requestId = neighborhoodRequest.current;
    try {
      const result = await fetchNeighborhood(
        algorithmMode,
        authorId,
        searchDepth,
        cap
      );
      if (requestId !== neighborhoodRequest.current) return;
      const author = result.nodes.find((node) => String(node.id) === String(authorId));
      if (!author) {
        setGraphStatus('ready');
        showToast('Автор не найден в графе.');
        return;
      }
      if (focus) Object.assign(author, { fx: 0, fy: 0 });
      setTopicNeighborhood({ nodes: result.nodes, links: result.links });
      setTopicNeighborhoodMemberships(result.memberships);
      setSelectedNode(author);
      if (focus) graphRef.current?.centerAt(0, 0, 400);
      setMainSearchNodeId(String(authorId));
      setHighlightedNodeIds(new Set([String(authorId)]));
      setGraphStatus('ready');
      setRightOpen(true);
    } catch (error) {
      if (requestId !== neighborhoodRequest.current) return;
      console.error('Topic author neighborhood API error:', error);
      setGraphStatus('error');
      showToast('Не удалось показать окружение автора.');
    } finally {
      if (requestId === neighborhoodRequest.current) setLoading(false);
    }
  };

  // FIX: «Найти» для кластера (после появления /graph/cluster-neighborhood).
  const handleTopicClusterChoose = async (communityId: number) => {
    const cap = vCap === 0 ? MAX_DISPLAYED_NODES : vCap;
    if (!Number.isInteger(cap) || cap < 1 || cap > MAX_DISPLAYED_NODES) {
      showToast(`Лимит вершин должен быть от 1 до ${MAX_DISPLAYED_NODES}.`);
      return;
    }

    setLoading(true);
    setGraphStatus('loading');
    setTopicNeighborhood(null);
    setTopicNeighborhoodMemberships(null);
    setSelectedNode(null);
    setMainSearchNodeId(null);
    setHighlightedNodeIds(new Set());
    setDashedNodeIds(new Set());
    try {
      const result = await fetchClusterNeighborhood(
        algorithmMode,
        communityId,
        searchDepth,
        cap
      );
      setTopicNeighborhood({ nodes: result.nodes, links: result.links });
      setTopicNeighborhoodMemberships(result.memberships);

      if (algorithmMode === 'leiden') {
        // В Leiden пунктиром выделяем авторов выбранного кластера.
        const dashed = new Set<string>();
        for (const node of result.nodes) {
          const comms = result.memberships.get(String(node.id)) ?? [];
          if (comms.includes(communityId)) dashed.add(String(node.id));
        }
        setDashedNodeIds(dashed);
        setHighlightedNodeIds(new Set());
      } else {
        // BigCLAM/GraphChi: обычным выделением — узел сообщества, по которому искали.
        const communityNodeId = `community-${communityId}`;
        setHighlightedNodeIds(
          result.nodes.some((n) => String(n.id) === communityNodeId)
            ? new Set([communityNodeId])
            : new Set()
        );
        setDashedNodeIds(new Set());
      }

      setGraphStatus(result.nodes.length > 0 ? 'ready' : 'empty');
      setRightOpen(true);
    } catch (error) {
      console.error('Topic cluster neighborhood API error:', error);
      setGraphStatus('error');
      showToast('Не удалось показать кластер (API ещё не готов).');
    } finally {
      setLoading(false);
    }
  };

  const toggleCommunityHighlight = (node: GraphNode) => {
    if (!node?.id) return;
    setHighlightedNodeIds((prev) => {
      const next = new Set(prev);
      const id = String(node.id);
      if (next.has(id)) next.delete(id);
      else next.add(id);
      return next;
    });
  };

  const onNodeClick = (node: GraphNode, event?: MouseEvent) => {
    if (
      event?.shiftKey &&
      algorithmMode === 'bigclam' &&
      isCommunityNode(node)
    ) {
      toggleCommunityHighlight(node);
      return;
    }

    if (clickTimerRef.current != null) {
      window.clearTimeout(clickTimerRef.current);
      clickTimerRef.current = null;
    }
    pendingClickNodeRef.current = node;
    clickTimerRef.current = window.setTimeout(() => {
      clickTimerRef.current = null;
      const n = pendingClickNodeRef.current;
      pendingClickNodeRef.current = null;
      if (n) handleSingleClick(n);
    }, DOUBLE_CLICK_MS);
  };

  const handleSingleClick = (node: GraphNode) => {
    setSelectedNode(node);
    setRightOpen(true);
  };

  const onNodeDoubleClick = (node: GraphNode) => {
    if (clickTimerRef.current != null) {
      window.clearTimeout(clickTimerRef.current);
      clickTimerRef.current = null;
    }
    pendingClickNodeRef.current = null;
    handleDoubleClick(node);
  };

  const handleDoubleClick = (node: GraphNode) => {
    if (algorithmMode !== 'bigclam') return;
    if (!isCommunityNode(node)) return;

    const communityId = Number(String(node.id).replace('community-', ''));
    if (!Number.isFinite(communityId)) return;

    let ids: number[] = [];
    if (highlightedNodeIds.size > 0) {
      for (const id of highlightedNodeIds) {
        if (String(id).startsWith('community-')) {
          const cid = Number(String(id).replace('community-', ''));
          if (Number.isFinite(cid)) ids.push(cid);
        }
      }
    }
    if (!ids.length) ids = [communityId];

    setDrilldownCommunityIds(ids);
    setDrilldownActive(true);
    setTopicNeighborhood(null);
    setTopicNeighborhoodMemberships(null);
    setSelectedNode(null);
    setHighlightedNodeIds(new Set());
    setDashedNodeIds(new Set());
    setMainSearchNodeId(null);
  };

  const onNodeRightClick = (node: GraphNode) => {
    if (algorithmMode !== 'bigclam') return;
    if (!isCommunityNode(node)) return;
    toggleCommunityHighlight(node);
  };

  const onBackgroundClick = () => {
    if (clickTimerRef.current != null) {
      window.clearTimeout(clickTimerRef.current);
      clickTimerRef.current = null;
    }
    pendingClickNodeRef.current = null;
    setSelectedNode(null);
  };

  const backToCommunities = useCallback(() => {
    neighborhoodRequest.current++;
    clearSemanticSearch();
    setDrilldownCommunityIds(null);
    setDrilldownActive(false);
    setAlgorithmMode('bigclam');
    setTopicNeighborhood(null);
    setTopicNeighborhoodMemberships(null);
    setSelectedNode(null);
    setHighlightedNodeIds(new Set());
    setDashedNodeIds(new Set());
    setMainSearchNodeId(null);
  }, [clearSemanticSearch]);

  const downloadGraph = useCallback(async () => {
    try {
      const source = lastFullJsonRef.current ?? limited.data;
      const graphFile = new Blob(
        [
          JSON.stringify(
            serializeGraphData(source, algorithmMode, displayedMemberships),
            null,
            2
          ),
        ],
        { type: 'application/json' }
      );
      const date = new Date().toISOString().slice(0, 10);
      const name = `graph-${algorithmMode}-${date}.json`;
      await saveBlobFile(graphFile, name);
    } catch (error) {
      console.error('Graph download API error:', error);
      showToast('Не удалось скачать JSON графа с сервера.');
    }
  }, [algorithmMode, displayedMemberships, limited.data, showToast]);

  const handleLeftTabClick = useCallback(
    (tab: LeftTab) => {
      if (leftOpen && leftTab === tab) {
        setLeftOpen(false);
      } else {
        setLeftOpen(true);
        setLeftTab(tab);
      }
    },
    [leftOpen, leftTab]
  );

  const zoomDoneRef = useRef(false);
  useEffect(() => {
    if (graphStatus === 'loading') {
      zoomDoneRef.current = false;
      return;
    }
    if (graphStatus !== 'ready' || zoomDoneRef.current) return;
    const graph = graphRef.current;
    if (!graph) return;
    const timer = window.setTimeout(() => {
      graph.zoom(INITIAL_ZOOM_SCALE, 400);
      zoomDoneRef.current = true;
    }, 600);
    return () => window.clearTimeout(timer);
  }, [graphStatus, algorithmMode]);

  const zoomIn = useCallback(() => {
    const g = graphRef.current as any;
    const current = g?.zoom?.() ?? INITIAL_ZOOM_SCALE;
    g?.zoom?.(Math.min(MAX_ZOOM_SCALE, current * 1.2), 200);
  }, []);
  const zoomOut = useCallback(() => {
    const g = graphRef.current as any;
    const current = g?.zoom?.() ?? INITIAL_ZOOM_SCALE;
    g?.zoom?.(Math.max(MIN_ZOOM_SCALE, current / 1.2), 200);
  }, []);
  const zoomReset = useCallback(() => {
    graphRef.current?.zoom(INITIAL_ZOOM_SCALE, 300);
  }, []);

  const onEnterDrilldown = useCallback(
    (ids: number[]) => {
      setDrilldownCommunityIds(ids);
      setDrilldownActive(true);
      setTopicNeighborhood(null);
      setTopicNeighborhoodMemberships(null);
      setSelectedNode(null);
      setHighlightedNodeIds(new Set());
      setDashedNodeIds(new Set());
      setMainSearchNodeId(null);
    },
    []
  );

  const clearSemanticResults = useCallback(() => {
    clearSemanticSearch();
    resetNeighborhood();
    setLoading(false);
    setGraphStatus('ready');
  }, [clearSemanticSearch, resetNeighborhood]);

  const onEscape = useCallback(() => {
    if (semanticSearch.state.status !== 'idle') {
      clearSemanticResults();
    } else if (drilldownActive || (drilldownCommunityIds?.length ?? 0) > 0) {
      backToCommunities();
    } else if (highlightedNodeIds.size > 0 || dashedNodeIds.size > 0) {
      setHighlightedNodeIds(new Set());
      setDashedNodeIds(new Set());
    }
  }, [
    drilldownActive,
    drilldownCommunityIds,
    highlightedNodeIds,
    dashedNodeIds,
    backToCommunities,
    clearSemanticResults,
    semanticSearch.state.status,
  ]);

  const toggleRightPanel = useCallback(() => {
    setRightOpen((v) => !v);
  }, []);

  const selectAllCommunities = useCallback((ids: string[]) => {
    setHighlightedNodeIds(new Set(ids));
  }, []);

  const clearSelection = useCallback(() => {
    setHighlightedNodeIds(new Set());
    setDashedNodeIds(new Set());
  }, []);

  useHotkeys({
    algorithmMode,
    highlightedNodeIds,
    drilldownActive,
    drilldownCommunityIds,
    fullGraphDataNodeCount: fullGraphData.nodes.length,
    visibleCommunityIds,
    switchAlgorithmMode,
    backToCommunities,
    onEnterDrilldown,
    onEscape,
    selectAllCommunities,
    clearSelection,
    onDownload: downloadGraph,
    toggleLeftTab: handleLeftTabClick,
    toggleRightPanel,
    zoomIn,
    zoomOut,
    zoomReset,
  });

  const nodeCanvasObject = useNodeCanvasObject({
    algorithmMode,
    highlightedNodeIds,
    semanticAuthorIds,
    mainSearchNodeId,
    communityColorMap,
    drilldownColors,
    drilldownActive,
    memberships: activeMemberships,
    dashedNodeIds,
  });

  return (
    <div className="app-container">
      <SummaryPanel
        key={algorithmMode}
        open={leftOpen}
        algorithm={algorithmMode}
        graphData={limited.data}
        memberships={displayedMemberships}
        activeTab={leftTab}
        onSelectTab={handleLeftTabClick}
        searchName={searchName}
        setSearchName={setSearchName}
        searchDepth={searchDepth}
        setSearchDepth={setSearchDepth}
        vCap={vCap}
        setVCap={setVCap}
        onApply={applyFiltersAndSearch}
        loading={loading}
        onTopicAuthorChoose={handleAuthorChoose}
        semanticSearch={
          <SemanticSearch
            {...semanticSearch}
            clear={clearSemanticResults}
            search={(query, threshold) => {
              clearSemanticResults();
              return semanticSearch.search(query, threshold);
            }}
            onAuthorChoose={(id) => handleAuthorChoose(id, true)}
            focusedAuthorId={topicNeighborhood ? mainSearchNodeId : null}
            visibleAuthorCount={visibleSemanticAuthorCount}
            matchedAuthorCount={semanticAuthorIds.size}
          />
        }
        onTopicClusterChoose={handleTopicClusterChoose}
      />

      <div className="graph-stage">
        <div className="mode-switch">
          <button
            type="button"
            className={`mode-btn ${
              algorithmMode === 'bigclam' ? 'active' : ''
            }`}
            onClick={() => switchAlgorithmMode('bigclam')}
          >
            BigCLAM
          </button>
          <button
            type="button"
            className={`mode-btn ${
              algorithmMode === 'graphchi' ? 'active' : ''
            }`}
            onClick={() => switchAlgorithmMode('graphchi')}
          >
            GraphChi
          </button>
          <button
            type="button"
            className={`mode-btn ${
              algorithmMode === 'leiden' ? 'active' : ''
            }`}
            onClick={() => switchAlgorithmMode('leiden')}
          >
            Leiden
          </button>
        </div>

        <GraphView
          key={`graph-${algorithmMode}`}
          graphData={displayLimited.data}
          viewportSize={viewportSize}
          viewportRef={viewportRef}
          graphRef={graphRef}
          minZoom={MIN_ZOOM_SCALE}
          maxZoom={MAX_ZOOM_SCALE}
          nodeCanvasObject={nodeCanvasObject}
          onNodeClick={(node: GraphNode, event: MouseEvent) => {
            if (
              pendingClickNodeRef.current &&
              pendingClickNodeRef.current.id === node.id &&
              !event?.shiftKey
            ) {
              onNodeDoubleClick(node);
            } else {
              onNodeClick(node, event);
            }
          }}
          onNodeRightClick={onNodeRightClick}
          onBackgroundClick={onBackgroundClick}
          linkColor={
            algorithmMode === 'bigclam'
              ? () => 'rgba(255,255,255,0.45)'
              : () => 'rgba(255,255,255,0.3)'
          }
          linkWidth={(link) => {
            const baseWidth = algorithmMode === 'bigclam' ? 1.5 : 1;
            const weight = link.weight;
            if (typeof weight !== 'number' || !Number.isFinite(weight) || weight <= 0) {
              return baseWidth * 0.6;
            }
            return Math.min(6, baseWidth + Math.log2(weight)) * 0.6;
          }}
          linkDirectionalParticles={() => 0}
        />

        {loading && (
          <div className="graph-status graph-status-loading">
            Сервер обрабатывает данные…
          </div>
        )}
        {!loading && graphStatus === 'error' && (
          <div className="graph-status graph-status-error">
            Сервер не запущен или API недоступен
          </div>
        )}
        {!loading && graphStatus === 'empty' && (
          <div className="graph-status graph-status-empty">
            {algorithmMode === 'bigclam'
              ? 'Результаты BigCLAM ещё не рассчитаны или отсутствуют'
              : algorithmMode === 'graphchi'
                ? 'Результаты GraphChi ещё не рассчитаны или отсутствуют'
                : 'Данные отсутствуют или ещё обрабатываются сервером'}
          </div>
        )}
      </div>

      <InfoPanel
        selectedNode={selectedNode}
        rightOpen={rightOpen}
        onToggleRight={() => setRightOpen((v) => !v)}
        showCommunityTopics={selectedCommunityId !== null}
        communityTopics={communityTopics}
        communityTopicsLoading={communityTopicsLoading}
        communityTopicsError={communityTopicsError}
        onDownloadGraph={downloadGraph}
        downloadDisabled={displayLimited.data.nodes.length === 0}
        backToCommunitiesVisible={Boolean(
          drilldownCommunityIds && drilldownCommunityIds.length > 0
        )}
        onBackToCommunities={backToCommunities}
      />

      {toast && (
        <div className="toast" role="status">
          {toast.text}
        </div>
      )}
    </div>
  );
}
