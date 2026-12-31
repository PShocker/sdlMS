#pragma once

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Files.h>
#include <wz/Node.h>

#include <any>
#include <cstdint>
#include <flat_map>
#include <string>

namespace sdlms {

enum class WzLanguage : uint8_t {
  kChinese,
  kEnglish,
};

class WzResource {
 public:
  // Character 资源查找器：具体 .img 资源优先查 sdlMS.wz 的 Character.img，
  // 不存在时回退 Data/Character/Character*.wz。Weapon、Hair 等目录本身仍
  // 优先走原 WZ，避免 sdlMS.wz 只放少量覆盖图片时截断目录枚举。
  class CharacterFiles {
   public:
    explicit CharacterFiles(wz::Files* fallback);

    wz::Node* find(const std::u16string& path) const;
    wz::Node* find(const std::string& path) const;

   private:
    wz::Files* fallback_;
  };

  // UI 资源查找器：先查 sdlMS.wz 的 UI.img，这条资源不存在时回退到原始的
  // Data/UI/UI*.wz。调用点保持 WzResource::ui_->find(...) 的写法即可。
  class UiFiles {
   public:
    explicit UiFiles(wz::Files* fallback);

    wz::Node* find(const std::u16string& path) const;
    wz::Node* find(const std::string& path) const;
    // 只查原始 Data/UI/UI*.wz（跳过 sdlMS.wz 的覆盖层）。sdlMS.wz 里的
    // 覆盖节点可能只带了部分状态（例如 Options 的 button:OK 只有 pressed），
    // 缺 normal 时用它补全。
    wz::Node* find_fallback(const std::u16string& path) const;
    wz::Node* find_fallback(const std::string& path) const;

   private:
    wz::Files* fallback_;
  };

  // NPC 资源查找器：先查 sdlMS.wz 的 Npc.img，这条资源不存在时回退到原始
  // Data/Npc/Npc*.wz。调用点保持 WzResource::npc_->find(...) 的写法即可。
  class NpcFiles {
   public:
    explicit NpcFiles(wz::Files* fallback);

    wz::Node* find(const std::u16string& path) const;
    wz::Node* find(const std::string& path) const;

   private:
    wz::Files* fallback_;
  };

  // Character 优先查 sdlMS.wz/Character.img，缺失时回退 Data/Character/Character*.wz。
  static inline CharacterFiles* character_;
  static inline wz::Files* effect_;
  static inline wz::Files* etc_;
  static inline wz::Files* item_;
  static inline wz::Files* map_;
  static inline wz::Files* mob_;
  static inline wz::Files* morph_;
  // NPC 优先读 sdlMS.wz 的 Npc.img，缺失时回退 Data/Npc/Npc*.wz（查找规则见
  // NpcFiles::find）。
  static inline NpcFiles* npc_;
  static inline wz::Files* quest_;
  static inline wz::Files* reactor_;
  static inline wz::Files* skill_;
  static inline wz::Files* sound_;
  static inline wz::Files* string_;
  static inline wz::Files* taming_mob_;
  // UI 优先读 sdlMS.wz 的 UI.img，缺失时回退 Data/UI/UI*.wz（查找规则见
  // UiFiles::find）。
  static inline UiFiles* ui_;

  // patch
  static inline wz::File* ms_;

  static void Init();
  static std::string LoadMapPath(uint32_t map_id);
  static wz::Node* LoadMapNode(uint32_t map_id);
  // 地图用的资源（Obj/Back/Tile 等 img，如 "Obj/elliniaHD.img/..."）：
  // 先查 sdlMS.wz 的 Map.img，没有再回退原 Map.wz；结果按路径缓存。
  static wz::Node* LoadMapAsset(const std::u16string& path);
  // 名称文本默认读 sdlMS.wz/String.img，缺失时回退原 String 文件。
  static wz::Node* LoadStringNode(const std::u16string& path);
  // 任务默认读 sdlMS.wz/QuestData.img，其他任务资源回退原 Quest 文件。
  static wz::Node* LoadQuestNode(const std::u16string& path);
  // 发射物贴图分属 Item.wz（Consume/020x.img/.../bullet、Cash/...）或
  // Skill.wz（<job>.img/skill/<id>/ball）；按路径直接选对所属 WZ，
  // 避免在另一棵 WZ 上做必然缺失的 find（Debug 构建会在那里断言）。
  static wz::Node* LoadBallNode(const std::u16string& path);
  // 反应堆模板查找：沿 info/link 链解析到真实模板（095 的复用型反应堆，
  // 如 0000002/0000008 link 到 0000001，link 目标可能再 link，限跳 8 层防环）。
  static wz::Node* LoadLinkReactorNode(const std::u16string& id);
  static SDL_Texture* LoadTexture(wz::Node* node);
  // 这个节点跟完 _inlink / _outlink / UOL 之后，是不是一块真的有像素的画布
  // （宽高都大于 1）。新版资源把「没有图」的槽位压成一块 1x1 的占位画布，
  // 只判「节点存在」会把它们当成有图。商城的空图案商品就靠这个剔掉。
  static bool HasCanvasArt(wz::Node* node);
  static SDL_FPoint LoadFpoint(wz::Node* node);
  // 按当前语言查找 String_cn.img / String_en.img，缺失时回退 String.img。
  static wz::Node* LoadMSNode(const std::u16string& key);
  // 按当前语言读取界面文案，缺失时返回 fallback。
  static std::u16string LoadMSString(const std::u16string& key,
                                     const std::u16string& fallback = u"");
  // sdlMS.wz/Game.img 里的整型配置项（key 形如 "experience_ac"）。这类倍率
  // 字段的约定是基础值 100 = 1 倍、200 = 2 倍。结果按 key 缓存，节点缺失或
  // 不是数值时返回 fallback。
  static int32_t LoadGameInt(const std::u16string& key, int32_t fallback);
  // 语言切换不重建 WZ 文件；新读取的文案立即使用所选语言。
  static void SetLanguage(WzLanguage language);
  static WzLanguage GetLanguage();

 private:
  static void InitKey();
  static void InitFiles();
  static wz::Node* LoadRealNodeTexture(wz::Node* node);
  static SDL_Texture* LoadNodeTexture(wz::Node* node);

  static inline WzLanguage language_ = WzLanguage::kChinese;
  static inline std::flat_map<wz::Node*, SDL_Texture*> texture_cache_;
  static inline std::flat_map<uint32_t, wz::Node*> map_node_cache_;
  static inline std::flat_map<std::u16string, wz::Node*> map_asset_cache_;
};

}  // namespace sdlms
