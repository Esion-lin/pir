// Drop-in replacement for slice::Batch only in the offline ablation.
// Use the same Outer::leaves traversal as refresh::Client for each primary root.
// Keep the key draws, destination buffers and backup preparation of Slice.
struct Batch {
    Outer tree;
    explicit Batch(size_t){}
    void accumulate(const Config& p,const u8* db,const B* keys,size_t n,
                    Ticket* tickets){
        for(size_t i=0;i<n;i++){
            vector<B> labels;
            tree.leaves(keys[i],p.d,labels);
            for(size_t u=0;u<p.d;u++){
                size_t c=labels[u].x[0]&(p.d-1);
                addrow(tickets[i].mask.data(),db+(u*p.d+c)*p.b,p.b);
            }
        }
    }
};
