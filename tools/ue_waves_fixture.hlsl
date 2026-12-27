struct V {float4 p:SV_Position;float2 u:TEXCOORD0;};
            struct G {float2 u:TEXCOORD0;float4 p:SV_Position;uint z:SV_RenderTargetArrayIndex;};
            V vert(uint id:SV_VertexID){V v=(V)0;v.p=float4(id,0,0,1);return v;}
            [maxvertexcount(3)] void geom(triangle V v[3],inout TriangleStream<G> t){
              [unroll] for(int i=0;i<3;i++){G g;g.u=v[i].u;g.p=v[i].p;g.z=0;t.Append(g);}
            }
