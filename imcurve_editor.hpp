#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <compare>
#include <cstddef>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <numeric>
#include <ranges>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "imcurve.hpp"

inline std::map<std::string, std::string> ImCurveEditorSettings;

template<std::floating_point T>
struct ImCurveEditor
{
private:
    static constexpr float kPadding = 8.0f;

    template<typename U, size_t N>
    struct CircularBuffer
    {
        CircularBuffer()
            : Data{}
            , First{0}
            , Count{0}
        {
        }

        void Add(const U& value)
        {
            Data[(First + Count) % N] = value;
            if (Count < N)
            {
                Count++;
            }
            else
            {
                First = (First + 1) % N;
            }
        }

        void Resize(size_t size)
        {
            assert(size <= Count);
            Count = size;
            if (!Count)
            {
                First = 0;
            }
        }

        U& operator[](size_t index)
        {
            return Data[(First + index) % N];
        }

        const U& operator[](size_t index) const
        {
            return Data[(First + index) % N];
        }

        void Clear()
        {
            Resize(0);
        }

        std::array<U, N> Data;
        size_t First;
        size_t Count;
    };

    struct Reference
    {
        Reference()
            : Index{-1}
            , Type{ImCurvePointType_Count}
        {
        }

        Reference(int index, ImCurvePointType type)
            : Index{index}
            , Type{type}
        {
        }

        explicit operator bool() const
        {
            return Index != -1;
        }

        bool operator==(const Reference& other) const
        {
            return Index == other.Index && Type == other.Type;
        }

        int Index;
        ImCurvePointType Type;
    };

    enum EditType
    {
        EditType_None,
        EditType_MoveCanvas,
        EditType_MovePoints,
        EditType_RectSelect,
    };

public:
    ImCurveEditor(std::string label, ImCurve<T> curve = {})
        : Label{std::move(label)}
        , History{}
        , HistoryIndex{0}
        , References{}
        , Viewport{}
        , EditStart{}
        , Edit{EditType_None}
        , IsEditStarted{false}
        , IsEditorOpen{false}
        , IsLoaded{false}
    {
        assert(curve.Points.empty() || !curve.Points.back().HasControl());
        History.Add(std::move(curve));
        GetCurve();
    }

    const ImCurve<T>& GetCurve()
    {
        if (IsLoaded || !ImGui::GetCurrentContext())
        {
            return History[HistoryIndex];
        }
        if (!ImGui::FindSettingsHandler("ImCurve"))
        {
            ImGuiSettingsHandler handler;
            handler.TypeName = "ImCurve";
            handler.TypeHash = ImHashStr("ImCurve");
            handler.ReadInitFn = [](ImGuiContext* context, ImGuiSettingsHandler* handler)
            {
                ImCurveEditorSettings.clear();
            };
            handler.ReadOpenFn = [](ImGuiContext* context, ImGuiSettingsHandler* handler, const char* name) -> void*
            {
                return &ImCurveEditorSettings[name];
            };
            handler.ReadLineFn = [](ImGuiContext* context, ImGuiSettingsHandler* handler, void* entry, const char* line)
            {
                if (*line)
                {
                    *static_cast<std::string*>(entry) = line;
                }
            };
            handler.WriteAllFn = [](ImGuiContext* context, ImGuiSettingsHandler* handler, ImGuiTextBuffer* output)
            {
                for (const auto& [name, curve] : ImCurveEditorSettings)
                {
                    output->appendf("[%s][%s]\n", handler->TypeName, name.data());
                    output->append(curve.data());
                    output->append("\n\n");
                }
            };
            ImGui::AddSettingsHandler(&handler);
            ImGuiContext& context = *ImGui::GetCurrentContext();
            if (context.SettingsLoaded && !context.SettingsIniData.empty())
            {
                std::string ini{context.SettingsIniData.begin(), context.SettingsIniData.end()};
                ImGui::LoadIniSettingsFromMemory(ini.data(), ini.size());
            }
        }
        if (ImGui::GetCurrentContext()->SettingsLoaded)
        {
            IsLoaded = true;
            auto settings = ImCurveEditorSettings.find(Label);
            if (settings != ImCurveEditorSettings.end())
            {
                std::istringstream input{settings->second};
                ImCurve<T> curve;
                if (input >> curve)
                {
                    History.Clear();
                    History.Add(std::move(curve));
                    HistoryIndex = 0;
                }
            }
        }
        return History[HistoryIndex];
    }

    void Draw(ImVec2 size = {-1.0f, -1.0f})
    {
        const char* label = Label.c_str();
        ImCurveRect<T> viewport{};
        if (!GetCurve().Points.empty())
        {
            viewport.Min = GetCurve().Points.front().Points[ImCurvePointType_Start];
            viewport.Max = viewport.Min;
            for (const ImCurvePoint<T>& point : GetCurve().Points)
            {
                viewport.Expand(point.Points[ImCurvePointType_Start]);
                if (point.HasControl())
                {
                    viewport.Expand(point.Points[ImCurvePointType_Control]);
                }
            }
        }
        if (viewport.GetWidth() == T{})
        {
            viewport.Min.X -= T{0.5};
            viewport.Max.X += T{0.5};
        }
        if (viewport.GetHeight() == T{})
        {
            viewport.Min.Y -= T{0.5};
            viewport.Max.Y += T{0.5};
        }
        if (size.x < 0.0f || size.y < 0.0f)
        {
            size = {ImGui::GetContentRegionAvail().x, 72.0f};
        }
        ImGui::TextUnformatted(label);
        ImGui::PushID(label);
        DrawInternal(label, size, viewport, false);
        if (IsEditorOpen)
        {
            ImGui::SetNextWindowSize(ImVec2{640.0f, 360.0f}, ImGuiCond_FirstUseEver);
            if (ImGui::Begin(label, &IsEditorOpen))
            {
                DrawInternal(label, ImGui::GetContentRegionAvail(), Viewport, true);
            }
            ImGui::End();
        }
        if (!IsEditorOpen)
        {
            Edit = EditType_None;
        }
        if (Edit == EditType_None)
        {
            IsEditStarted = false;
        }
        ImGui::PopID();
    }

private:
    void DrawInternal(const char* label, ImVec2 size, ImCurveRect<T>& viewport, bool editor)
    {
        ImVec2 canvasMin = ImGui::GetCursorScreenPos();
        ImVec2 canvasMax{canvasMin.x + size.x, canvasMin.y + size.y};
        ImVec2 plotSize{std::max(size.x - kPadding * 2.0f, 1.0f), std::max(size.y - kPadding * 2.0f, 1.0f)};
        ImGui::InvisibleButton("Canvas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        if (!editor && ImGui::IsItemClicked())
        {
            if (!IsEditorOpen)
            {
                Viewport = viewport;
            }
            IsEditorOpen = true;
        }
        bool isHovered = ImGui::IsItemHovered();
        bool isActive = ImGui::IsItemActive();
        ImGuiIO& io = ImGui::GetIO();
        Reference hoveredReference;
        if (editor && isHovered)
        {
            float hoveredPointDistanceSquared = 64.0f;
            for (int point = 0; point < GetCurve().Points.size(); point++)
            {
                for (int i = 0; i < ImCurvePointType_Count; i++)
                {
                    ImCurvePointType type = ImCurvePointType(i);
                    ImVec2 position = Project(GetCurve().Points[point].Points[type], viewport, canvasMin, plotSize);
                    float x = position.x - io.MousePos.x;
                    float y = position.y - io.MousePos.y;
                    float distanceSquared = x * x + y * y;
                    if (distanceSquared <= hoveredPointDistanceSquared)
                    {
                        hoveredPointDistanceSquared = distanceSquared;
                        hoveredReference = {point, ImCurvePointType(i)};
                    }
                }
            }
        }
        if (editor)
        {
            ImCurve<T> curve = GetCurve();
            if (isHovered && io.MouseWheel != 0.0f)
            {
                ImCurveVec2<T> cursor = Unproject(io.MousePos, viewport, canvasMin, plotSize);
                T zoom = std::pow(1.1f, -io.MouseWheel);
                viewport.Min.X = cursor.X + (viewport.Min.X - cursor.X) * zoom;
                viewport.Max.X = cursor.X + (viewport.Max.X - cursor.X) * zoom;
                viewport.Min.Y = cursor.Y + (viewport.Min.Y - cursor.Y) * zoom;
                viewport.Max.Y = cursor.Y + (viewport.Max.Y - cursor.Y) * zoom;
            }
            if (isHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
            {
                if (hoveredReference)
                {
                    References = {hoveredReference};
                    ImGui::OpenPopup("Point");
                }
                else
                {
                    Edit = EditType_MoveCanvas;
                    IsEditStarted = true;
                }
            }
            if (isHovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !hoveredReference)
            {
                IsEditStarted = true;
                ImCurvePoint<T> point;
                point.Points[ImCurvePointType_Start] = Unproject(io.MousePos, viewport, canvasMin, plotSize);
                curve.Points.insert(std::lower_bound(curve.Points.begin(), curve.Points.end(), point), point);
                References.clear();
                Edit = EditType_None;
            }
            else if (isHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
                if (hoveredReference)
                {
                    auto selectedPoint = std::find(References.begin(), References.end(), hoveredReference);
                    if (io.KeyCtrl)
                    {
                        if (selectedPoint == References.end())
                        {
                            References.push_back(hoveredReference);
                        }
                        else
                        {
                            References.erase(selectedPoint);
                        }
                    }
                    else
                    {
                        if (selectedPoint == References.end())
                        {
                            References = {hoveredReference};
                        }
                        Edit = EditType_MovePoints;
                        IsEditStarted = true;
                    }
                }
                else
                {
                    if (!io.KeyCtrl)
                    {
                        References.clear();
                    }
                    Edit = EditType_RectSelect;
                    IsEditStarted = true;
                    EditStart = io.MousePos;
                }
            }
            ImCurveVec2<T> mouseDelta{io.MouseDelta.x / plotSize.x * viewport.GetWidth(), -io.MouseDelta.y / plotSize.y * viewport.GetHeight()};
            switch (Edit)
            {
            case EditType_MovePoints:
            {
                if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
                {
                    Edit = EditType_None;
                    break;
                }
                for (const Reference& point : References)
                {
                    ImCurveVec2<T>& value = curve.Points[point.Index].Points[point.Type];
                    value.X += mouseDelta.X;
                    value.Y += mouseDelta.Y;
                }
                break;
            }
            case EditType_RectSelect:
            {
                References.clear();
                float x = io.MousePos.x - EditStart.x;
                float y = io.MousePos.y - EditStart.y;
                if (x * x + y * y >= 16.0f)
                {
                    ImCurveRect<float> selection{{EditStart.x, EditStart.y}, {EditStart.x, EditStart.y}};
                    selection.Expand({io.MousePos.x, io.MousePos.y});
                    for (int point = 0; point < curve.Points.size(); point++)
                    {
                        for (int i = 0; i < ImCurvePointType_Count; i++)
                        {
                            ImCurvePointType type = ImCurvePointType(i);
                            ImVec2 position = Project(curve.Points[point].Points[type], viewport, canvasMin, plotSize);
                            if (selection.Contains({position.x, position.y}))
                            {
                                References.push_back({point, type});
                            }
                        }
                    }
                }
                if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
                {
                    Edit = EditType_None;
                }
                break;
            }
            case EditType_MoveCanvas:
            {
                if (ImGui::IsMouseReleased(ImGuiMouseButton_Right))
                {
                    Edit = EditType_None;
                    break;
                }
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
                viewport.Min.X -= mouseDelta.X;
                viewport.Max.X -= mouseDelta.X;
                viewport.Min.Y -= mouseDelta.Y;
                viewport.Max.Y -= mouseDelta.Y;
                break;
            }
            }
            if (ImGui::BeginPopup("Point"))
            {
                if (!References.empty())
                {
                    int point = References.front().Index;
                    int interpolationType = curve.Points[point].InterpolationType;
                    for (int type = 0; type < std::size(kImCurveInterpolationType); type++)
                    {
                        ImGui::RadioButton(kImCurveInterpolationType[type], &interpolationType, type);
                    }
                    if (interpolationType != curve.Points[point].InterpolationType)
                    {
                        IsEditStarted = true;
                        std::optional<ImCurvePoint<T>> end;
                        if (point + 1 < curve.Points.size())
                        {
                            end = curve.Points[point + 1];
                        }
                        curve.Points[point].SetInterpolationType(ImCurveInterpolationType(interpolationType), end);
                        ImGui::CloseCurrentPopup();
                    }
                }
                ImGui::EndPopup();
            }
            if (isHovered || isActive)
            {
                if ((ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) && !References.empty())
                {
                    IsEditStarted = true;
                    std::vector<int> points;
                    points.reserve(References.size());
                    for (const Reference& point : References)
                    {
                        points.push_back(point.Index);
                    }
                    std::sort(points.begin(), points.end(), std::greater<int>{});
                    points.erase(std::unique(points.begin(), points.end()), points.end());
                    References.clear();
                    for (int point : points)
                    {
                        assert(point < curve.Points.size());
                        curve.Points.erase(curve.Points.begin() + point);
                    }
                }
                if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z) && HistoryIndex > 0)
                {
                    HistoryIndex--;
                    curve = GetCurve();
                    References.clear();
                }
                if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_R) && HistoryIndex + 1 < History.Count)
                {
                    HistoryIndex++;
                    curve = GetCurve();
                    References.clear();
                }
            }
            if (!curve.Points.empty())
            {
                std::vector<size_t> order(curve.Points.size());
                std::iota(order.begin(), order.end(), 0);
                std::stable_sort(order.begin(), order.end(), [&curve](size_t left, size_t right)
                {
                    return curve.Points[left] < curve.Points[right];
                });
                std::vector<ImCurvePoint<T>> points;
                std::vector<Reference> selectedPoints;
                points.reserve(curve.Points.size());
                selectedPoints.reserve(References.size());
                for (size_t point : order)
                {
                    for (Reference selectedPoint : References)
                    {
                        if (selectedPoint.Index == point)
                        {
                            selectedPoint.Index = points.size();
                            selectedPoints.push_back(selectedPoint);
                        }
                    }
                    points.push_back(std::move(curve.Points[point]));
                }
                curve.Points = std::move(points);
                References = std::move(selectedPoints);
                for (size_t point = 0; point < curve.Points.size(); point++)
                {
                    std::optional<ImCurvePoint<T>> end;
                    if (point + 1 < curve.Points.size())
                    {
                        end = curve.Points[point + 1];
                    }
                    curve.Points[point].SetInterpolationType(curve.Points[point].InterpolationType, end);
                }
                assert(!curve.Points.back().HasControl());
            }
            if (curve != GetCurve())
            {
                if (IsEditStarted)
                {
                    History.Resize(HistoryIndex + 1);
                    History.Add(curve);
                    HistoryIndex = History.Count - 1;
                    IsEditStarted = false;
                }
                else
                {
                    History[HistoryIndex] = curve;
                }
                std::ostringstream output;
                output << GetCurve();
                ImCurveEditorSettings[label] = output.str();
                ImGui::MarkIniSettingsDirty();
            }
        }
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(canvasMin, canvasMax, true);
        ImGuiCol frameColor = ImGuiCol_FrameBg;
        if (!editor && IsEditorOpen)
        {
            frameColor = ImGuiCol_FrameBgActive;
        }
        else if (!editor && isHovered)
        {
            frameColor = ImGuiCol_FrameBgHovered;
        }
        drawList->AddRectFilled(canvasMin, canvasMax, ImGui::GetColorU32(frameColor));
        ImU32 sampleColor = ImGui::GetColorU32(ImGuiCol_Text);
        ImU32 handleColor = ImGui::GetColorU32(ImGuiCol_Text, 0.4f);
        if (editor)
        {
            ImU32 axisColor = ImGui::GetColorU32(ImGuiCol_TextDisabled, 0.65f);
            ImU32 gridColor = ImGui::GetColorU32(ImGuiCol_TextDisabled, 0.15f);
            ImU32 textColor = ImGui::GetColorU32(ImGuiCol_Text);
            T stepX = std::exp2(std::ceil(std::log2(viewport.GetWidth() / T{10})));
            T stepY = std::exp2(std::ceil(std::log2(viewport.GetHeight() / T{10})));
            T stepX1 = std::ceil(viewport.Min.X / stepX) * stepX;
            T stepY1 = std::ceil(viewport.Min.Y / stepY) * stepY;
            for (T x = stepX1; x <= viewport.Max.X; x += stepX)
            {
                float screenX = Project({x, viewport.Min.Y}, viewport, canvasMin, plotSize).x;
                drawList->AddLine({screenX, canvasMin.y}, {screenX, canvasMax.y}, gridColor);
                std::string gridLabel = std::format("{:.3g}", x);
                float labelX = std::clamp(screenX + 3.0f, canvasMin.x, canvasMax.x - ImGui::CalcTextSize(gridLabel.data()).x);
                drawList->AddText({labelX, canvasMax.y - ImGui::GetTextLineHeight()}, textColor, gridLabel.data());
            }
            for (T y = stepY1; y <= viewport.Max.Y; y += stepY)
            {
                float screenY = Project({viewport.Min.X, y}, viewport, canvasMin, plotSize).y;
                drawList->AddLine({canvasMin.x, screenY}, {canvasMax.x, screenY}, gridColor);
                std::string gridLabel = std::format("{:.3g}", y);
                float labelY = std::clamp(screenY - ImGui::GetTextLineHeight(), canvasMin.y, canvasMax.y - ImGui::GetTextLineHeight());
                drawList->AddText({canvasMin.x + 3.0f, labelY}, textColor, gridLabel.data());
            }
            if (viewport.Min.X <= T{} && viewport.Max.X >= T{})
            {
                float screenX = Project({T{}, viewport.Min.Y}, viewport, canvasMin, plotSize).x;
                drawList->AddLine({screenX, canvasMin.y}, {screenX, canvasMax.y}, axisColor);
            }
            if (viewport.Min.Y <= T{} && viewport.Max.Y >= T{})
            {
                float screenY = Project({viewport.Min.X, T{}}, viewport, canvasMin, plotSize).y;
                drawList->AddLine({canvasMin.x, screenY}, {canvasMax.x, screenY}, axisColor);
            }
        }
        static constexpr float kPixelsPerSample = 4.0f;
        int sampleCount = std::max(int(std::ceil(plotSize.x / kPixelsPerSample)), 1);
        std::vector<ImVec2> samples;
        samples.reserve(sampleCount + 2);
        for (size_t startPoint = 0; startPoint + 1 < GetCurve().Points.size(); startPoint++)
        {
            const ImCurvePoint<T>& start = GetCurve().Points[startPoint];
            const ImCurvePoint<T>& end = GetCurve().Points[startPoint + 1];
            if (editor && start.HasControl())
            {
                ImVec2 control = Project(start.Points[ImCurvePointType_Control], viewport, canvasMin, plotSize);
                drawList->AddLine(Project(start.Points[ImCurvePointType_Start], viewport, canvasMin, plotSize), control, handleColor);
                drawList->AddLine(control, Project(end.Points[ImCurvePointType_Start], viewport, canvasMin, plotSize), handleColor);
            }
            T startX = start.Points[ImCurvePointType_Start].X;
            T endX = end.Points[ImCurvePointType_Start].X;
            T width = endX - startX;
            samples.clear();
            samples.push_back(Project(start.Points[ImCurvePointType_Start], viewport, canvasMin, plotSize));
            if (width > std::numeric_limits<T>::epsilon())
            {
                for (int sample = 1; sample < sampleCount; sample++)
                {
                    T alpha = T(sample) / T(sampleCount);
                    T x = startX + width * alpha;
                    samples.push_back(Project({x, GetCurve().Sample(x, startPoint)}, viewport, canvasMin, plotSize));
                }
                if (start.InterpolationType == ImCurveInterpolationType_Square && start.Points[ImCurvePointType_Start].Y != end.Points[ImCurvePointType_Start].Y)
                {
                    samples.push_back(Project({endX, start.Points[ImCurvePointType_Start].Y}, viewport, canvasMin, plotSize));
                }
            }
            samples.push_back(Project(end.Points[ImCurvePointType_Start], viewport, canvasMin, plotSize));
            drawList->AddPolyline(samples.data(), samples.size(), sampleColor, 2.0f, ImDrawFlags_None);
        }
        static constexpr float kUnselectedRadius = 3.0f;
        static constexpr float kSelectedRadius = 6.0f;
        if (!GetCurve().Points.empty())
        {
            ImVec2 front = Project(GetCurve().Points.front().Points[ImCurvePointType_Start], viewport, canvasMin, plotSize);
            ImVec2 back = Project(GetCurve().Points.back().Points[ImCurvePointType_Start], viewport, canvasMin, plotSize);
            drawList->AddLine({canvasMin.x, front.y}, front, sampleColor, 2.0f);
            drawList->AddLine(back, {canvasMax.x, back.y}, sampleColor, 2.0f);
        }
        for (const ImCurvePoint<T>& point : GetCurve().Points)
        {
            drawList->AddCircleFilled(Project(point.Points[ImCurvePointType_Start], viewport, canvasMin, plotSize), 1.0f, sampleColor);
        }
        if (editor)
        {
            for (int point = 0; point < GetCurve().Points.size(); point++)
            {
                if (GetCurve().Points[point].HasControl())
                {
                    assert(point + 1 < GetCurve().Points.size());
                    ImVec2 control = Project(GetCurve().Points[point].Points[ImCurvePointType_Control], viewport, canvasMin, plotSize);
                    Reference reference{point, ImCurvePointType_Control};
                    float radius = kUnselectedRadius;
                    if (std::ranges::find(References, reference) != References.end() || hoveredReference == reference)
                    {
                        radius = kSelectedRadius;
                    }
                    drawList->AddCircleFilled(control, radius, sampleColor);
                }
                ImVec2 position = Project(GetCurve().Points[point].Points[ImCurvePointType_Start], viewport, canvasMin, plotSize);
                Reference reference{point, ImCurvePointType_Start};
                float radius = kUnselectedRadius;
                if (std::ranges::find(References, reference) != References.end() || hoveredReference == reference)
                {
                    radius = kSelectedRadius;
                }
                drawList->AddCircleFilled(position, radius, sampleColor);
            }
        }
        drawList->AddRect(canvasMin, canvasMax, ImGui::GetColorU32(ImGuiCol_Border));
        drawList->PopClipRect();
        if (editor && Edit == EditType_RectSelect)
        {
            ImCurveRect<float> selection{{EditStart.x, EditStart.y}, {EditStart.x, EditStart.y}};
            selection.Expand({io.MousePos.x, io.MousePos.y});
            drawList->PushClipRect(canvasMin, canvasMax, true);
            drawList->AddRectFilled(selection.Min.To<ImVec2>(), selection.Max.To<ImVec2>(), ImGui::GetColorU32(ImGuiCol_Header, 0.2f));
            drawList->AddRect(selection.Min.To<ImVec2>(), selection.Max.To<ImVec2>(), ImGui::GetColorU32(ImGuiCol_Header));
            drawList->PopClipRect();
        }
    }

    ImVec2 Project(const ImCurveVec2<T>& value, const ImCurveRect<T>& view, const ImVec2& min, const ImVec2& size) const
    {
        T x = (value.X - view.Min.X) / view.GetWidth();
        T y = (value.Y - view.Min.Y) / view.GetHeight();
        return {float(min.x + kPadding + x * size.x), float(min.y + kPadding + (T{1} - y) * size.y)};
    }

    ImCurveVec2<T> Unproject(const ImVec2& value, const ImCurveRect<T>& view, const ImVec2& min, const ImVec2& size) const
    {
        T x = (value.x - min.x - kPadding) / size.x;
        T y = 1.0f - (value.y - min.y - kPadding) / size.y;
        return {view.Min.X + x * view.GetWidth(), view.Min.Y + y * view.GetHeight()};
    }

    std::string Label;
    CircularBuffer<ImCurve<T>, 64> History;
    size_t HistoryIndex;
    std::vector<Reference> References;
    ImCurveRect<T> Viewport;
    ImVec2 EditStart;
    EditType Edit;
    bool IsEditStarted;
    bool IsEditorOpen;
    bool IsLoaded;
};
