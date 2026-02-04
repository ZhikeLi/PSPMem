#ifndef UPDATABLE_MIN_HEAP_H
#define UPDATABLE_MIN_HEAP_H

#include <vector>
#include <unordered_map>
#include <functional>
#include <stdexcept>

template<typename Key, typename Value>
class UpdatableMinHeap {
public:
    struct Node {
        Key key;     
        Value value; 
    };

private:
    std::vector<Node> heap;                     
    std::unordered_map<Value, size_t>& pos_map; 

    void sift_up(size_t index) {
        if (index == 0) return;
        size_t parent_index = (index - 1) / 2;
        if (heap[index].key < heap[parent_index].key) {
            swap_nodes(index, parent_index);
            sift_up(parent_index);
        }
    }

    void sift_down(size_t index) {
        size_t left_child = 2 * index + 1;
        size_t right_child = 2 * index + 2;
        size_t smallest = index;

        if (left_child < heap.size() && heap[left_child].key < heap[smallest].key) {
            smallest = left_child;
        }
        if (right_child < heap.size() && heap[right_child].key < heap[smallest].key) {
            smallest = right_child;
        }

        if (smallest != index) {
            swap_nodes(index, smallest);
            sift_down(smallest);
        }
    }

    void swap_nodes(size_t i, size_t j) {
        pos_map[heap[i].value] = j;
        pos_map[heap[j].value] = i;
        std::swap(heap[i], heap[j]);
    }

public:
    explicit UpdatableMinHeap(std::unordered_map<Value, size_t>& map) : pos_map(map) {}

    bool empty() const { return heap.empty(); }
    size_t size() const { return heap.size(); }

    const Node& top() const {
        if (empty()) throw std::out_of_range("Heap is empty");
        return heap[0];
    }

    void pop() {
        if (empty()) throw std::out_of_range("Heap is empty");
        pos_map.erase(heap[0].value);
        if (heap.size() > 1) {
            heap[0] = heap.back();
            pos_map[heap[0].value] = 0;
            heap.pop_back();
            sift_down(0);
        } else {
            heap.pop_back();
        }
    }

    // Remove specified element from heap based on value (page_id)
    bool pop(const Value& value) {
        // Check if element exists
        if (pos_map.find(value) == pos_map.end()) {
            return false;  // Element does not exist
        }
        
        size_t index = pos_map[value];
        pos_map.erase(value);
        
        // Remove directly if it's the last element
        if (index == heap.size() - 1) {
            heap.pop_back();
            return true;
        }
        
        // Replace with the last element
        Key old_key = heap[index].key;
        heap[index] = heap.back();
        pos_map[heap[index].value] = index;
        heap.pop_back();
        
        // Adjust up or down based on the new key value
        if (heap[index].key < old_key) {
            sift_up(index);
        } else {
            sift_down(index);
        }
        
        return true;
    }

    void push(const Node& node) {
        heap.push_back(node);
        size_t index = heap.size() - 1;
        pos_map[node.value] = index;
        sift_up(index);
    }

    void update(size_t index, const Key& new_key) {
        Key old_key = heap[index].key;
        heap[index].key = new_key;
        if (new_key < old_key) sift_up(index);
        else sift_down(index);
    }

    void clear() {
        heap.clear();
        pos_map.clear();
    }

    const std::vector<Node>& get_data() const { return heap; }
};

#endif // UPDATABLE_MIN_HEAP_H