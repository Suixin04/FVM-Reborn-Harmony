import { AbilityConstant, appMemoryOptimizer } from '@kit.AbilityKit';
import { hilog } from '@kit.PerformanceAnalysisKit';

const DOMAIN = 0x4656;
const TAG = 'FVM_Memory';

export class MemoryBridge {
  public static evictModulePages(reason: string): void {
    try {
      appMemoryOptimizer.evictModuleFilePages(['entry'])
        .then(() => {
          hilog.info(DOMAIN, TAG, 'API26 appMemoryOptimizer.evictModuleFilePages succeeded (reason=%{public}s)',
            reason);
        })
        .catch((err: Error) => {
          hilog.warn(DOMAIN, TAG, 'evictModuleFilePages skipped (reason=%{public}s): %{public}s',
            reason, JSON.stringify(err));
        });
    } catch (err) {
      hilog.warn(DOMAIN, TAG, 'appMemoryOptimizer unavailable: %{public}s', JSON.stringify(err));
    }
  }

  public static handleMemoryLevel(level: AbilityConstant.MemoryLevel): void {
    hilog.warn(DOMAIN, TAG, 'onMemoryLevel received: %{public}d', level);
    if (level === AbilityConstant.MemoryLevel.MEMORY_LEVEL_LOW ||
      level === AbilityConstant.MemoryLevel.MEMORY_LEVEL_CRITICAL) {
      MemoryBridge.evictModulePages(`memory_level_${level}`);
    }
  }
}
